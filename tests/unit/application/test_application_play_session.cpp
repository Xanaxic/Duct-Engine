#include "engine/application/application_worlds.h"

#include "engine/application/render_path.h"
#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/identity/typed_guid.h"
#include "engine/core/io/vfs.h"
#include "engine/core/time/simulation_step.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/name_tag.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/scene_unknown_component_store.h"
#include "engine/scene/components/velocity.h"
#include "engine/scene/components/viewport.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <type_traits>
#include <vector>

namespace {

using namespace duct;

struct ExtensionComponent {
    int value = 0;
};
struct MissingCodecComponent {
    int value = 0;
};

class ApplicationPlaySessionTest : public ::testing::Test {
  protected:
    void SetUp() override {
        ASSERT_TRUE(state.mainWorld.Initialize().IsOk());
        state.simulateMainWorld = false;
    }

    app::ApplicationWorlds state;
};

TEST_F(ApplicationPlaySessionTest, ClonePreservesAuthoredSceneByPersistentIdentity) {
    auto& main = state.mainWorld;
    const std::array entities{
        main.sceneWorld.CreateEntity().Unwrap(), main.sceneWorld.CreateEntity().Unwrap(),
        main.sceneWorld.CreateEntity().Unwrap(), main.sceneWorld.CreateEntity().Unwrap(),
        main.sceneWorld.CreateEntity().Unwrap()};
    std::vector<core::SceneEntityId> ids;
    for (std::size_t i = 0; i < entities.size(); ++i) {
        ids.push_back(*main.sceneWorld.GetSceneId(entities[i]));
        ASSERT_TRUE(main.sceneWorld.SetName(entities[i], "Entity " + std::to_string(i)).IsOk());
        ASSERT_TRUE(
            main.sceneWorld
                .SetTransform(entities[i], {.position = {static_cast<float>(i), 2, 3},
                                            .rotation = math::Quat::FromAxisAngle({0, 1, 0}, 0.3F),
                                            .scale = {1 + static_cast<float>(i), 2, 3}})
                .IsOk());
    }
    ASSERT_TRUE(main.sceneWorld.SetParent(entities[2], entities[0]).IsOk());
    ASSERT_TRUE(main.sceneWorld.SetParent(entities[1], entities[0]).IsOk());
    ASSERT_TRUE(main.sceneWorld.SetParent(entities[3], entities[1]).IsOk());
    ASSERT_TRUE(main.sceneWorld.SetTag(entities[1], "play-tag").IsOk());
    const core::AssetId meshId = core::GenerateAssetIdV4();
    const core::AssetId materialId = core::GenerateAssetIdV4();
    const core::AssetId environmentId = core::GenerateAssetIdV4();
    ASSERT_TRUE(main.world
                    .AddComponent<scene::MeshRenderer>(
                        entities[1], scene::MeshRenderer{.meshRef = {.assetId = meshId},
                                                         .materials = {{.assetId = materialId}},
                                                         .visible = false})
                    .IsOk());
    ASSERT_TRUE(
        main.world
            .AddComponent<scene::EnvironmentComponent>(
                entities[2], scene::EnvironmentComponent{.environment = {.assetId = environmentId},
                                                         .isActive = false})
            .IsOk());
    camera::CameraComponent camera;
    camera.projection = camera::ProjectionType::Orthographic;
    camera.fovY = 0.65F;
    camera.nearPlane = 0.3F;
    camera.farPlane = 640;
    camera.orthoSize = 17;
    camera.priority = 9;
    camera.active = false;
    ASSERT_TRUE(main.world.AddComponent<camera::CameraComponent>(entities[3], camera).IsOk());
    auto registered = main.sceneWorld.RegisterSnapshotCodec<ExtensionComponent, ExtensionComponent>(
        "play extension",
        [](const ExtensionComponent& value) { return Result<ExtensionComponent>::Ok(value); },
        [](ecs::World& world, ecs::EntityHandle entity, const ExtensionComponent& value) {
            return world.AddComponent<ExtensionComponent>(entity, value).Map([](auto) {});
        });
    ASSERT_TRUE(registered.IsOk());
    ASSERT_TRUE(
        main.world.AddComponent<ExtensionComponent>(entities[0], ExtensionComponent{41}).IsOk());
    main.world.GetSingleton<scene::UnknownComponentStore>().Unwrap().get().byEntity[ids[3]] = {
        {.typeHash = 42, .schemaVersion = 7, .payload = {std::byte{0}, std::byte{255}}}};
    main.world.SetSingleton<scene::Viewport>(scene::Viewport{1.75F});
    const auto dirtyBefore = main.world.GetSingleton<scene::TransformDirtyQueue>().Unwrap().get();
    ASSERT_TRUE(state.RequestPlaySession(app::PlaySessionAction::Start).IsOk());
    ASSERT_TRUE(state.ApplyPlaySessionRequest(nullptr).IsOk());
    ASSERT_NE(state.playSession, nullptr);
    auto& play = state.playSession->runtime;
    EXPECT_NE(&play.world, &main.world);
    ASSERT_EQ(play.sceneWorld.EntityCount(), entities.size());
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const auto cloned = play.sceneWorld.FindBySceneId(ids[i]);
        ASSERT_TRUE(cloned.has_value());
        EXPECT_EQ(play.sceneWorld.GetName(*cloned), "Entity " + std::to_string(i));
        const auto& transform = play.world.GetComponent<scene::Transform>(*cloned).Unwrap().get();
        EXPECT_EQ(transform.position, (math::float3{static_cast<float>(i), 2, 3}));
        EXPECT_EQ(transform.rotation, math::Quat::FromAxisAngle({0, 1, 0}, 0.3F));
        EXPECT_EQ(transform.scale, (math::float3{1 + static_cast<float>(i), 2, 3}));
    }
    EXPECT_FALSE(play.sceneWorld.GetParent(*play.sceneWorld.FindBySceneId(ids[4])).has_value());
    const auto root = *play.sceneWorld.FindBySceneId(ids[0]);
    const auto tagged = *play.sceneWorld.FindBySceneId(ids[1]);
    const auto environment = *play.sceneWorld.FindBySceneId(ids[2]);
    const auto gameCamera = *play.sceneWorld.FindBySceneId(ids[3]);
    const auto children = play.sceneWorld.GetChildren(root);
    ASSERT_EQ(children.size(), 2U);
    EXPECT_EQ(play.sceneWorld.GetSceneId(children[0]), ids[2]);
    EXPECT_EQ(play.sceneWorld.GetSceneId(children[1]), ids[1]);
    EXPECT_EQ(play.sceneWorld.GetParent(gameCamera), tagged);
    EXPECT_EQ(play.sceneWorld.FindByTag("play-tag"), tagged);
    const auto& clonedMesh = play.world.GetComponent<scene::MeshRenderer>(tagged).Unwrap().get();
    EXPECT_EQ(clonedMesh.meshRef.assetId, meshId);
    ASSERT_EQ(clonedMesh.materials.size(), 1U);
    EXPECT_EQ(clonedMesh.materials[0].assetId, materialId);
    EXPECT_FALSE(clonedMesh.visible);
    EXPECT_EQ(play.world.GetComponent<scene::EnvironmentComponent>(environment)
                  .Unwrap()
                  .get()
                  .environment.assetId,
              environmentId);
    EXPECT_FALSE(
        play.world.GetComponent<scene::EnvironmentComponent>(environment).Unwrap().get().isActive);
    const auto& clonedCamera =
        play.world.GetComponent<camera::CameraComponent>(gameCamera).Unwrap().get();
    EXPECT_EQ(clonedCamera.projection, camera.projection);
    EXPECT_FLOAT_EQ(clonedCamera.fovY, camera.fovY);
    EXPECT_FLOAT_EQ(clonedCamera.nearPlane, camera.nearPlane);
    EXPECT_FLOAT_EQ(clonedCamera.farPlane, camera.farPlane);
    EXPECT_FLOAT_EQ(clonedCamera.orthoSize, 17);
    EXPECT_EQ(clonedCamera.priority, 9);
    EXPECT_EQ(clonedCamera.active, camera.active);
    EXPECT_EQ(play.world.GetComponent<ExtensionComponent>(root).Unwrap().get().value, 41);
    const auto unknown = play.sceneWorld.GetUnknownComponents(ids[3]);
    ASSERT_EQ(unknown.size(), 1U);
    EXPECT_EQ(unknown[0].typeHash, 42U);
    EXPECT_EQ(unknown[0].schemaVersion, 7U);
    EXPECT_EQ(unknown[0].payload, (std::vector{std::byte{0}, std::byte{255}}));
    EXPECT_FLOAT_EQ(play.world.GetSingleton<scene::Viewport>().Unwrap().get().aspectRatio, 1.75F);
    EXPECT_EQ(main.world.GetSingleton<scene::TransformDirtyQueue>().Unwrap().get().entities,
              dirtyBefore.entities);
    EXPECT_EQ(main.world.GetSingleton<scene::TransformDirtyQueue>().Unwrap().get().queued,
              dirtyBefore.queued);
}

TEST_F(ApplicationPlaySessionTest, KeepsLocalLightComponentsInAnIsolatedPlayWorld) {
    auto& edit = state.mainWorld;
    const auto entity = edit.sceneWorld.CreateEntity().Unwrap();
    const auto id = edit.sceneWorld.GetSceneId(entity).value();
    const scene::PointLight point{
        .color = {1, 0.4F, 0.1F}, .intensity = 3, .range = 9, .enabled = false};
    const scene::SpotLight spot{.color = {0.3F, 1, 2},
                                .intensity = 6,
                                .range = 8,
                                .innerHalfAngle = 0.2F,
                                .outerHalfAngle = 0.8F};
    ASSERT_TRUE(edit.world.AddComponent<scene::PointLight>(entity, point).IsOk());
    ASSERT_TRUE(edit.world.AddComponent<scene::SpotLight>(entity, spot).IsOk());
    const scene::RectangleLight rectangle{
        .luminance = 7.5F, .width = 1.25F, .height = .75F, .range = 3.0F};
    ASSERT_TRUE(edit.world.AddComponent<scene::RectangleLight>(entity, rectangle).IsOk());
    ASSERT_TRUE(state.RequestPlaySession(app::PlaySessionAction::Start).IsOk());
    auto entered = state.ApplyPlaySessionRequest(nullptr);
    ASSERT_TRUE(entered.IsOk()) << entered.GetError().Message();
    ASSERT_NE(state.playSession, nullptr);
    auto& play = state.playSession->runtime;
    auto clone = play.sceneWorld.FindBySceneId(id);
    ASSERT_TRUE(clone.has_value());
    auto* playPoint = play.world.TryGetComponent<scene::PointLight>(*clone);
    auto* playSpot = play.world.TryGetComponent<scene::SpotLight>(*clone);
    ASSERT_NE(playPoint, nullptr);
    ASSERT_NE(playSpot, nullptr);
    auto* playRectangle = play.world.TryGetComponent<scene::RectangleLight>(*clone);
    ASSERT_NE(playRectangle, nullptr);
    EXPECT_FLOAT_EQ(playRectangle->luminance, rectangle.luminance);
    EXPECT_FLOAT_EQ(playRectangle->width, rectangle.width);
    EXPECT_FLOAT_EQ(playRectangle->height, rectangle.height);
    EXPECT_TRUE(playRectangle->enabled);
    playRectangle->enabled = false;
    EXPECT_EQ(playPoint->color, point.color);
    EXPECT_FLOAT_EQ(playPoint->intensity, point.intensity);
    EXPECT_FLOAT_EQ(playPoint->range, point.range);
    EXPECT_FALSE(playPoint->enabled);
    EXPECT_EQ(playSpot->color, spot.color);
    EXPECT_FLOAT_EQ(playSpot->intensity, spot.intensity);
    EXPECT_FLOAT_EQ(playSpot->range, spot.range);
    EXPECT_FLOAT_EQ(playSpot->innerHalfAngle, spot.innerHalfAngle);
    EXPECT_FLOAT_EQ(playSpot->outerHalfAngle, spot.outerHalfAngle);
    EXPECT_TRUE(playSpot->enabled);
    playPoint->enabled = true;
    playSpot->outerHalfAngle = 1.0F;
    ASSERT_TRUE(state.RequestPlaySession(app::PlaySessionAction::Stop).IsOk());
    ASSERT_TRUE(state.ApplyPlaySessionRequest(nullptr).IsOk());
    EXPECT_FALSE(edit.world.TryGetComponent<scene::PointLight>(entity)->enabled);
    EXPECT_TRUE(edit.world.TryGetComponent<scene::RectangleLight>(entity)->enabled);
    EXPECT_FLOAT_EQ(edit.world.TryGetComponent<scene::SpotLight>(entity)->outerHalfAngle,
                    spot.outerHalfAngle);
}

TEST_F(ApplicationPlaySessionTest, StopDiscardsChangesWithoutTouchingTheEditWorld) {
    auto& edit = state.mainWorld;
    const auto root = edit.sceneWorld.CreateEntity().Unwrap();
    const auto child = edit.sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(edit.sceneWorld.SetParent(child, root).IsOk());
    ASSERT_TRUE(edit.sceneWorld.SetName(root, "Original").IsOk());
    ASSERT_TRUE(edit.sceneWorld.SetName(child, "Child").IsOk());
    ASSERT_TRUE(edit.sceneWorld
                    .SetTransform(root, {.position = {2, 3, 4},
                                         .rotation = math::Quat::FromAxisAngle({1, 0, 0}, 0.4F),
                                         .scale = {2, 3, 4}})
                    .IsOk());
    const auto rootId = *edit.sceneWorld.GetSceneId(root);
    const auto childId = *edit.sceneWorld.GetSceneId(child);
    const std::array beforeTransforms{
        edit.world.GetComponent<scene::Transform>(root).Unwrap().get(),
        edit.world.GetComponent<scene::Transform>(child).Unwrap().get()};
    const auto dirtyBefore = edit.world.GetSingleton<scene::TransformDirtyQueue>().Unwrap().get();
    ASSERT_TRUE(state.RequestPlaySession(app::PlaySessionAction::Start).IsOk());
    ASSERT_TRUE(state.ApplyPlaySessionRequest(nullptr).IsOk());
    auto& play = state.playSession->runtime;
    ASSERT_TRUE(play.sceneWorld.SetName(*play.sceneWorld.FindBySceneId(rootId), "Changed").IsOk());
    ASSERT_TRUE(play.sceneWorld
                    .SetTransform(*play.sceneWorld.FindBySceneId(rootId), {.position = {8, 9, 10}})
                    .IsOk());
    ASSERT_TRUE(play.sceneWorld.DestroyEntity(*play.sceneWorld.FindBySceneId(childId)).IsOk());
    ASSERT_TRUE(play.sceneWorld.CreateEntity().IsOk());
    ASSERT_TRUE(state.RequestPlaySession(app::PlaySessionAction::Stop).IsOk());
    ASSERT_TRUE(state.ApplyPlaySessionRequest(nullptr).IsOk());
    EXPECT_EQ(state.playSession, nullptr);
    EXPECT_FALSE(state.PlayWorld().has_value());
    EXPECT_EQ(edit.sceneWorld.EntityCount(), 2U);
    EXPECT_EQ(edit.sceneWorld.FindBySceneId(rootId), root);
    EXPECT_EQ(edit.sceneWorld.FindBySceneId(childId), child);
    EXPECT_EQ(edit.sceneWorld.GetName(root), "Original");
    EXPECT_EQ(edit.sceneWorld.GetName(child), "Child");
    EXPECT_EQ(edit.sceneWorld.GetParent(child), root);
    const std::array ids{rootId, childId};
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const auto entity = *edit.sceneWorld.FindBySceneId(ids[i]);
        const auto& transform = edit.world.GetComponent<scene::Transform>(entity).Unwrap().get();
        EXPECT_EQ(transform.position, beforeTransforms[i].position);
        EXPECT_EQ(transform.rotation, beforeTransforms[i].rotation);
        EXPECT_EQ(transform.scale, beforeTransforms[i].scale);
    }
    EXPECT_EQ(edit.world.GetSingleton<scene::TransformDirtyQueue>().Unwrap().get().entities,
              dirtyBefore.entities);
    EXPECT_EQ(edit.world.GetSingleton<scene::TransformDirtyQueue>().Unwrap().get().queued,
              dirtyBefore.queued);
}

TEST_F(ApplicationPlaySessionTest, MissingCodecRejectsTheSessionAndLeavesTheSourceIntact) {
    const auto entity = state.mainWorld.sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(
        state.mainWorld.world.AddComponent<MissingCodecComponent>(entity, MissingCodecComponent{73})
            .IsOk());
    const auto id = state.mainWorld.sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(state.RequestPlaySession(app::PlaySessionAction::Start).IsOk());
    auto applied = state.ApplyPlaySessionRequest(nullptr);
    ASSERT_TRUE(applied.IsErr());
    EXPECT_EQ(applied.GetError().Code(), ErrorCode::ComponentTypeNotFound);
    EXPECT_EQ(state.playSession, nullptr);
    EXPECT_EQ(state.mainWorld.sceneWorld.EntityCount(), 1U);
    EXPECT_EQ(state.mainWorld.sceneWorld.GetSceneId(entity), id);
    EXPECT_EQ(
        state.mainWorld.world.GetComponent<MissingCodecComponent>(entity).Unwrap().get().value, 73);
    state.playSessionError = std::move(applied).TakeError();
    auto reported = state.TakePlaySessionError();
    ASSERT_TRUE(reported.has_value());
    EXPECT_EQ(reported->Code(), ErrorCode::ComponentTypeNotFound);
    EXPECT_FALSE(state.TakePlaySessionError().has_value());
}

TEST_F(ApplicationPlaySessionTest, RestoreFailureNeverPublishesAHalfClonedSession) {
    const auto entity = state.mainWorld.sceneWorld.CreateEntity().Unwrap();
    auto registered =
        state.mainWorld.sceneWorld.RegisterSnapshotCodec<ExtensionComponent, ExtensionComponent>(
            "failing extension",
            [](const ExtensionComponent& value) { return Result<ExtensionComponent>::Ok(value); },
            [](ecs::World&, ecs::EntityHandle, const ExtensionComponent&) {
                return Result<void>::Err(ErrorCode::InvalidData, "restore failed",
                                         ErrorSubsystem::Application);
            });
    ASSERT_TRUE(registered.IsOk());
    ASSERT_TRUE(
        state.mainWorld.world.AddComponent<ExtensionComponent>(entity, ExtensionComponent{11})
            .IsOk());
    ASSERT_TRUE(state.RequestPlaySession(app::PlaySessionAction::Start).IsOk());
    auto applied = state.ApplyPlaySessionRequest(nullptr);
    ASSERT_TRUE(applied.IsErr());
    EXPECT_EQ(applied.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(state.playSession, nullptr);
    EXPECT_EQ(state.mainWorld.sceneWorld.EntityCount(), 1U);
    EXPECT_EQ(state.mainWorld.world.GetComponent<ExtensionComponent>(entity).Unwrap().get().value,
              11);
}

TEST_F(ApplicationPlaySessionTest, RequestsAreDeferredAndRejectInvalidTransitions) {
    const auto absentStop = state.RequestPlaySession(app::PlaySessionAction::Stop);
    ASSERT_TRUE(absentStop.IsErr());
    EXPECT_EQ(absentStop.GetError().Code(), ErrorCode::InvalidState);
    ASSERT_TRUE(state.RequestPlaySession(app::PlaySessionAction::Start).IsOk());
    EXPECT_EQ(state.playSession, nullptr);
    const auto pendingStart = state.RequestPlaySession(app::PlaySessionAction::Start);
    ASSERT_TRUE(pendingStart.IsErr());
    EXPECT_EQ(pendingStart.GetError().Code(), ErrorCode::InvalidState);
    ASSERT_TRUE(state.ApplyPlaySessionRequest(nullptr).IsOk());
    const auto activeStart = state.RequestPlaySession(app::PlaySessionAction::Start);
    ASSERT_TRUE(activeStart.IsErr());
    EXPECT_EQ(activeStart.GetError().Code(), ErrorCode::InvalidState);
    ASSERT_TRUE(state.PlayWorld().has_value());
    static_assert(
        std::is_same_v<decltype(state.PlayWorld()->sceneWorld.get()), const scene::World&>);
    ASSERT_TRUE(state.RequestPlaySession(app::PlaySessionAction::Stop).IsOk());
    EXPECT_NE(state.playSession, nullptr);
    ASSERT_TRUE(state.ApplyPlaySessionRequest(nullptr).IsOk());
    EXPECT_EQ(state.playSession, nullptr);
}

TEST_F(ApplicationPlaySessionTest, FixedStepsAdvanceOnlyTheSelectedSimulationWorld) {
    const auto entity = state.mainWorld.sceneWorld.CreateEntity().Unwrap();
    const auto id = *state.mainWorld.sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(state.mainWorld.world
                    .AddComponent<scene::Velocity>(entity, scene::Velocity{.linear = {4, 0, 0}})
                    .IsOk());
    ASSERT_TRUE(state.StepSimulation(0.25F, 0).IsOk());
    EXPECT_EQ(state.mainWorld.world.GetComponent<scene::Transform>(entity).Unwrap().get().position,
              (math::float3{}));
    EXPECT_TRUE(state.mainWorld.world.GetSingleton<time::SimulationStep>().IsErr());
    ASSERT_TRUE(state.RequestPlaySession(app::PlaySessionAction::Start).IsOk());
    ASSERT_TRUE(state.ApplyPlaySessionRequest(nullptr).IsOk());
    ASSERT_TRUE(state.StepSimulation(0.25F, 1).IsOk());
    const auto cloned = *state.playSession->runtime.sceneWorld.FindBySceneId(id);
    EXPECT_EQ(state.playSession->runtime.world.GetComponent<scene::Transform>(cloned)
                  .Unwrap()
                  .get()
                  .position,
              (math::float3{1, 0, 0}));
    EXPECT_EQ(state.mainWorld.world.GetComponent<scene::Transform>(entity).Unwrap().get().position,
              (math::float3{}));
    ASSERT_TRUE(state.RequestPlaySession(app::PlaySessionAction::Stop).IsOk());
    ASSERT_TRUE(state.ApplyPlaySessionRequest(nullptr).IsOk());
    state.simulateMainWorld = true;
    ASSERT_TRUE(state.StepSimulation(0.25F, 2).IsOk());
    EXPECT_EQ(state.mainWorld.world.GetComponent<scene::Transform>(entity).Unwrap().get().position,
              (math::float3{1, 0, 0}));
}

class SceneSourcePath final : public app::IRenderPath {
  public:
    explicit SceneSourcePath(std::unique_ptr<scene_renderer::RenderSceneSource> value)
        : source(std::move(value)) {}
    auto Name() const noexcept -> std::string_view override { return "headless scene source"; }
    auto Tick(app::EngineContext&) -> Result<void> override { return Result<void>::Ok(); }
    auto BuildFrameGraph(app::RenderPathFrameContext&) -> Result<void> override {
        return Result<void>::Ok();
    }
    void OnFramebufferResized(app::EngineContext&, std::uint32_t, std::uint32_t) override {}
    void Shutdown(app::RenderPathShutdownContext) override { source.reset(); }
    auto AttachWorld(const scene_renderer::RenderSceneWorldDesc& desc)
        -> Result<render::WorldId> override {
        attachedWorld = desc.world;
        return source->AttachWorld(desc);
    }
    auto DetachWorld(render::WorldId id) -> Result<void> override {
        entitiesAtDetach = attachedWorld->GetEntityCount();
        attachedWorld = nullptr;
        return source->DetachWorld(id);
    }
    std::unique_ptr<scene_renderer::RenderSceneSource> source;
    const ecs::World* attachedWorld = nullptr;
    std::size_t entitiesAtDetach = 0;
};

TEST_F(ApplicationPlaySessionTest, StopDetachesTheWorldBeforeDestroyingIt) {
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.singleThread = true}).IsOk());
    io::VFS vfs;
    resource::AssetRegistry assets;
    resource::Registry resources(vfs);
    ASSERT_TRUE(state.mainWorld.sceneWorld.CreateEntity().IsOk());
    auto created = scene_renderer::RenderSceneSource::Create(
        {.mainWorld = {.world = &state.mainWorld.world,
                       .sceneWorld = &state.mainWorld.sceneWorld,
                       .computeWorldTransforms = &state.mainWorld.computeWorldTransforms,
                       .cameraSystem = &state.mainWorld.cameraSystem},
         .jobSystem = &jobs,
         .vfs = &vfs,
         .assetRegistry = &assets,
         .resourceRegistry = &resources});
    ASSERT_TRUE(created.IsOk());
    SceneSourcePath path(std::move(created).Unwrap());
    ASSERT_TRUE(state.RequestPlaySession(app::PlaySessionAction::Start).IsOk());
    ASSERT_TRUE(state.ApplyPlaySessionRequest(&path).IsOk());
    const auto id = *state.PlayWorld()->renderWorldId;
    ASSERT_TRUE(state.RequestPlaySession(app::PlaySessionAction::Stop).IsOk());
    ASSERT_TRUE(state.ApplyPlaySessionRequest(&path).IsOk());
    EXPECT_EQ(path.entitiesAtDetach, 1U);
    EXPECT_FALSE(state.PlayWorld().has_value());
    auto detached = path.source->Capture(
        {{.serial = {1}, .worldId = id, .outputId = {"play"}, .extent = {32, 32}}});
    ASSERT_TRUE(detached.IsErr());
    EXPECT_EQ(detached.GetError().Code(), ErrorCode::InvalidData);
    path.source.reset();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST_F(ApplicationPlaySessionTest, EqualPriorityCameraKeepsItsPersistentWinnerAcrossClone) {
    auto& main = state.mainWorld;
    const auto parent = main.sceneWorld.CreateEntityWithId({3, 1}).Unwrap();
    const auto first = main.sceneWorld.CreateEntityWithId({1, 1}).Unwrap();
    const auto second = main.sceneWorld.CreateEntityWithId({2, 1}).Unwrap();
    ASSERT_TRUE(main.sceneWorld.SetTransform(parent, {}).IsOk());
    ASSERT_TRUE(main.sceneWorld.SetTransform(first, {.position = {1, 0, 5}}).IsOk());
    ASSERT_TRUE(main.sceneWorld.SetTransform(second, {.position = {2, 0, 5}}).IsOk());
    ASSERT_TRUE(main.world.AddComponent<camera::CameraComponent>(first).IsOk());
    ASSERT_TRUE(main.world.AddComponent<camera::CameraComponent>(second).IsOk());
    ASSERT_TRUE(main.sceneWorld.SetParent(second, parent).IsOk());
    ASSERT_TRUE(main.sceneWorld.SetParent(first, parent).IsOk());
    main.computeWorldTransforms.OnUpdate();
    const auto selected = camera::FindActiveCamera(main.world);
    ASSERT_TRUE(selected);
    const auto winner = main.sceneWorld.GetSceneId(*selected);
    ASSERT_TRUE(winner);
    ASSERT_TRUE(state.RequestPlaySession(app::PlaySessionAction::Start).IsOk());
    ASSERT_TRUE(state.ApplyPlaySessionRequest(nullptr).IsOk());
    auto& play = state.playSession->runtime;
    play.computeWorldTransforms.OnUpdate();
    const auto clonedWinner = camera::FindActiveCamera(play.world);
    ASSERT_TRUE(clonedWinner);
    EXPECT_EQ(play.sceneWorld.GetSceneId(*clonedWinner), winner);
    EXPECT_EQ(main.sceneWorld.GetChildren(parent), (std::vector{second, first}));
    EXPECT_EQ(camera::FindActiveCamera(main.world), selected);
}

} // namespace
