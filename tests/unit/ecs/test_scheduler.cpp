#include "engine/ecs/scheduler.h"
#include "engine/ecs/system.h"
#include "engine/ecs/world.h"

#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <vector>

using namespace duct::ecs;

namespace {

// Components used purely to express access overlaps in tests.
struct CompX {};
struct CompY {};
struct SceneCameraViewResource {};
struct RenderViewDataResource {};
struct DirectionalLightComponent {};
struct RenderLightingDataResource {};

// A system that records its execution into a shared order log and carries a
// caller-supplied SystemAccess.
class RecordingSystem : public System {
  public:
    RecordingSystem(World& world, std::vector<int>& log, int tag, SystemAccess access,
                    duct::Result<void> error = duct::Result<void>::Ok())
        : System(world), log_(log), tag_(tag), access_(std::move(access)),
          error_(std::move(error)) {}

    void OnUpdate() override { log_.push_back(tag_); }

    [[nodiscard]] auto DeclareAccess() const -> SystemAccess override { return access_; }
    [[nodiscard]] auto LastError() const -> duct::Result<void> override { return error_; }

  private:
    std::vector<int>& log_;
    int tag_;
    SystemAccess access_;
    duct::Result<void> error_;
};

} // namespace

TEST(Scheduler, ReportsFirstRegisteredSystemErrorAfterAllStagesFinish) {
    World world;
    std::vector<int> log;
    RecordingSystem first(
        world, log, 1, {},
        duct::Result<void>::Err(duct::ErrorCode::InvalidData, "first", duct::ErrorSubsystem::ECS));
    RecordingSystem second(world, log, 2, {},
                           duct::Result<void>::Err(duct::ErrorCode::EntityNotFound, "second",
                                                   duct::ErrorSubsystem::ECS));
    RecordingSystem last(world, log, 3, {});
    Scheduler scheduler(world);
    scheduler.RegisterSystem(Stage::Update, first);
    scheduler.RegisterSystem(Stage::PreUpdate, second);
    scheduler.RegisterSystem(Stage::EndFrame, last);
    ASSERT_TRUE(scheduler.Build().IsOk());

    const auto result = scheduler.Execute();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(result.GetError().Message(), "first");
    EXPECT_EQ(log, (std::vector<int>{2, 1, 3}));
}

// Registration assigns sequential, distinct SystemIds.
TEST(Scheduler, RegisterAssignsDistinctIds) {
    World w;
    std::vector<int> log;
    RecordingSystem a(w, log, 1, SystemAccess{});
    RecordingSystem b(w, log, 2, SystemAccess{});

    Scheduler sched(w);
    const SystemId idA = sched.RegisterSystem(Stage::Update, a);
    const SystemId idB = sched.RegisterSystem(Stage::Update, b);
    EXPECT_NE(idA, idB);
}

// Two independent systems (no access overlap, no ordering) share a single bucket.
TEST(Scheduler, IndependentSystemsShareBucket) {
    World w;
    std::vector<int> log;
    RecordingSystem a(w, log, 1, SystemAccess{}.Reads<CompX>());
    RecordingSystem b(w, log, 2, SystemAccess{}.Reads<CompY>());

    Scheduler sched(w);
    sched.RegisterSystem(Stage::Update, a);
    sched.RegisterSystem(Stage::Update, b);
    ASSERT_TRUE(sched.Build().IsOk());

    EXPECT_EQ(sched.BucketCount(Stage::Update), 1u);
    ASSERT_TRUE(sched.Execute().IsOk());
    EXPECT_EQ(log.size(), 2u);
}

// Write/read conflict on the same component forces two buckets, low id first.
TEST(Scheduler, WriteReadConflictSerializes) {
    World w;
    std::vector<int> log;
    RecordingSystem writer(w, log, 1, SystemAccess{}.Writes<CompX>());
    RecordingSystem reader(w, log, 2, SystemAccess{}.Reads<CompX>());

    Scheduler sched(w);
    sched.RegisterSystem(Stage::Update, writer);
    sched.RegisterSystem(Stage::Update, reader);
    ASSERT_TRUE(sched.Build().IsOk());

    EXPECT_EQ(sched.BucketCount(Stage::Update), 2u);
    ASSERT_TRUE(sched.Execute().IsOk());
    ASSERT_EQ(log.size(), 2u);
    EXPECT_EQ(log[0], 1); // writer (lower id) before reader
    EXPECT_EQ(log[1], 2);
}

// write/write conflict on a resource also serializes.
TEST(Scheduler, ResourceWriteWriteConflictSerializes) {
    World w;
    std::vector<int> log;
    RecordingSystem a(w, log, 1, SystemAccess{}.WritesResource<CompX>());
    RecordingSystem b(w, log, 2, SystemAccess{}.WritesResource<CompX>());

    Scheduler sched(w);
    sched.RegisterSystem(Stage::Update, a);
    sched.RegisterSystem(Stage::Update, b);
    ASSERT_TRUE(sched.Build().IsOk());
    EXPECT_EQ(sched.BucketCount(Stage::Update), 2u);
}

// write/write conflict on the same component also serializes, low id first.
TEST(Scheduler, ComponentWriteWriteConflictSerializes) {
    World w;
    std::vector<int> log;
    RecordingSystem first(w, log, 1, SystemAccess{}.Writes<CompX>());
    RecordingSystem second(w, log, 2, SystemAccess{}.Writes<CompX>());

    Scheduler sched(w);
    sched.RegisterSystem(Stage::Update, first);
    sched.RegisterSystem(Stage::Update, second);
    ASSERT_TRUE(sched.Build().IsOk());

    EXPECT_EQ(sched.BucketCount(Stage::Update), 2u);
    ASSERT_TRUE(sched.Execute().IsOk());
    ASSERT_EQ(log.size(), 2u);
    EXPECT_EQ(log[0], 1);
    EXPECT_EQ(log[1], 2);
}

// write/read conflict on the same resource serializes, low id first.
TEST(Scheduler, ResourceWriteReadConflictSerializes) {
    World w;
    std::vector<int> log;
    RecordingSystem writer(w, log, 1, SystemAccess{}.WritesResource<RenderViewDataResource>());
    RecordingSystem reader(w, log, 2, SystemAccess{}.ReadsResource<RenderViewDataResource>());

    Scheduler sched(w);
    sched.RegisterSystem(Stage::Update, writer);
    sched.RegisterSystem(Stage::Update, reader);
    ASSERT_TRUE(sched.Build().IsOk());

    EXPECT_EQ(sched.BucketCount(Stage::Update), 2u);
    ASSERT_TRUE(sched.Execute().IsOk());
    ASSERT_EQ(log.size(), 2u);
    EXPECT_EQ(log[0], 1);
    EXPECT_EQ(log[1], 2);
}

// read/read on the same resource does not conflict, so both share one bucket.
TEST(Scheduler, ResourceReadReadDoesNotConflict) {
    World w;
    std::vector<int> log;
    RecordingSystem first(w, log, 1, SystemAccess{}.ReadsResource<RenderViewDataResource>());
    RecordingSystem second(w, log, 2, SystemAccess{}.ReadsResource<RenderViewDataResource>());

    Scheduler sched(w);
    sched.RegisterSystem(Stage::Update, first);
    sched.RegisterSystem(Stage::Update, second);
    ASSERT_TRUE(sched.Build().IsOk());

    EXPECT_EQ(sched.BucketCount(Stage::Update), 1u);
    ASSERT_TRUE(sched.Execute().IsOk());
    ASSERT_EQ(log.size(), 2u);
}

// Explicit before/after edge orders otherwise-independent systems.
TEST(Scheduler, ExplicitAfterEdgeOrders) {
    World w;
    std::vector<int> log;
    // 'first' has no constraints; 'second' declares after=first.
    Scheduler sched(w);
    RecordingSystem first(w, log, 10, SystemAccess{});
    const SystemId idFirst = sched.RegisterSystem(Stage::Update, first);

    SystemAccess secondAccess;
    secondAccess.after.push_back(idFirst);
    RecordingSystem second(w, log, 20, secondAccess);
    sched.RegisterSystem(Stage::Update, second);

    ASSERT_TRUE(sched.Build().IsOk());
    ASSERT_TRUE(sched.Execute().IsOk());
    ASSERT_EQ(log.size(), 2u);
    EXPECT_EQ(log[0], 10);
    EXPECT_EQ(log[1], 20);
}

// Mirrors scene preview PreRender: lighting is access-independent from camera
// extraction, but the render path requires frame-identical orchestration.
TEST(Scheduler, ScenePreviewPreRenderDependenciesProduceOneSystemPerBucket) {
    World w;
    std::vector<int> log;
    RecordingSystem camera(w, log, 10, SystemAccess{}.WritesResource<SceneCameraViewResource>());
    RecordingSystem renderCamera(w, log, 20,
                                 SystemAccess{}
                                     .ReadsResource<SceneCameraViewResource>()
                                     .WritesResource<RenderViewDataResource>());
    RecordingSystem lighting(w, log, 30,
                             SystemAccess{}
                                 .Reads<DirectionalLightComponent>()
                                 .WritesResource<RenderLightingDataResource>());

    Scheduler sched(w);
    const SystemId cameraId = sched.RegisterSystem(Stage::PreRender, camera);
    const SystemId renderCameraId = sched.RegisterSystem(Stage::PreRender, renderCamera);
    const SystemId lightingId = sched.RegisterSystem(Stage::PreRender, lighting);

    ASSERT_TRUE(sched.AddDependency(cameraId, renderCameraId).IsOk());
    ASSERT_TRUE(sched.AddDependency(renderCameraId, lightingId).IsOk());
    ASSERT_TRUE(sched.Build().IsOk());

    ASSERT_EQ(sched.BucketCount(Stage::PreRender), 3u);
    EXPECT_EQ(sched.BucketSystems(Stage::PreRender, 0), std::vector<SystemId>{cameraId});
    EXPECT_EQ(sched.BucketSystems(Stage::PreRender, 1), std::vector<SystemId>{renderCameraId});
    EXPECT_EQ(sched.BucketSystems(Stage::PreRender, 2), std::vector<SystemId>{lightingId});

    ASSERT_TRUE(sched.Execute().IsOk());
    ASSERT_EQ(log.size(), 3u);
    EXPECT_EQ(log[0], 10);
    EXPECT_EQ(log[1], 20);
    EXPECT_EQ(log[2], 30);
}

TEST(Scheduler, AddDependencyRejectsInvalidEdges) {
    World w;
    std::vector<int> log;
    RecordingSystem preUpdate(w, log, 1, SystemAccess{});
    RecordingSystem update(w, log, 2, SystemAccess{});

    Scheduler sched(w);
    const SystemId preUpdateId = sched.RegisterSystem(Stage::PreUpdate, preUpdate);
    const SystemId updateId = sched.RegisterSystem(Stage::Update, update);

    EXPECT_TRUE(sched.AddDependency(preUpdateId, updateId).IsErr());
    EXPECT_TRUE(sched.AddDependency(preUpdateId, preUpdateId).IsErr());
    EXPECT_TRUE(sched.AddDependency(preUpdateId, 99).IsErr());
}

// AddDependency invalidates a prior Build(); Execute must fail until rebuilt
// and the rebuilt graph honours the new edge.
TEST(Scheduler, AddDependencyInvalidatesBuild) {
    World w;
    std::vector<int> log;
    RecordingSystem first(w, log, 1, SystemAccess{});
    RecordingSystem second(w, log, 2, SystemAccess{});

    Scheduler sched(w);
    const SystemId firstId = sched.RegisterSystem(Stage::Update, first);
    const SystemId secondId = sched.RegisterSystem(Stage::Update, second);
    ASSERT_TRUE(sched.Build().IsOk());
    ASSERT_TRUE(sched.AddDependency(firstId, secondId).IsOk());

    EXPECT_TRUE(sched.Execute().IsErr());

    ASSERT_TRUE(sched.Build().IsOk());
    ASSERT_TRUE(sched.Execute().IsOk());
    ASSERT_EQ(log.size(), 2u);
    EXPECT_EQ(log[0], 1);
    EXPECT_EQ(log[1], 2);
}

// Repeated AddDependency calls and repeated before/after entries are
// deduplicated and do not break the build.
TEST(Scheduler, DuplicateDependenciesAreDeduplicatedWithoutBreakingBuild) {
    World w;
    std::vector<int> log;
    RecordingSystem first(w, log, 1, SystemAccess{});

    SystemAccess secondAccess;
    secondAccess.after.push_back(0);
    secondAccess.after.push_back(0);
    RecordingSystem second(w, log, 2, secondAccess);

    Scheduler sched(w);
    const SystemId firstId = sched.RegisterSystem(Stage::Update, first);
    const SystemId secondId = sched.RegisterSystem(Stage::Update, second);
    ASSERT_TRUE(sched.AddDependency(firstId, secondId).IsOk());
    ASSERT_TRUE(sched.AddDependency(firstId, secondId).IsOk());

    ASSERT_TRUE(sched.Build().IsOk());
    EXPECT_EQ(sched.BucketCount(Stage::Update), 2u);
    EXPECT_EQ(sched.BucketSystems(Stage::Update, 0), (std::vector<SystemId>{firstId}));
    EXPECT_EQ(sched.BucketSystems(Stage::Update, 1), (std::vector<SystemId>{secondId}));

    ASSERT_TRUE(sched.Execute().IsOk());
    ASSERT_EQ(log.size(), 2u);
    EXPECT_EQ(log[0], 1);
    EXPECT_EQ(log[1], 2);
}

// Two AddDependency edges that close a cycle are accepted on insertion and
// reported by Build as InvalidData.
TEST(Scheduler, AddDependencyCycleFailsBuildWithInvalidData) {
    World w;
    std::vector<int> log;
    RecordingSystem first(w, log, 1, SystemAccess{});
    RecordingSystem second(w, log, 2, SystemAccess{});

    Scheduler sched(w);
    const SystemId firstId = sched.RegisterSystem(Stage::Update, first);
    const SystemId secondId = sched.RegisterSystem(Stage::Update, second);
    ASSERT_TRUE(sched.AddDependency(firstId, secondId).IsOk());
    ASSERT_TRUE(sched.AddDependency(secondId, firstId).IsOk());

    const auto result = sched.Build();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(result.GetError().Message()).find("Cycle"), std::string::npos);
}

// Explicit ordering can reverse registration order for conflicting systems
// without being misreported as a cycle.
TEST(Scheduler, ExplicitOrderingCanReverseConflictingRegistrationOrder) {
    World w;
    std::vector<int> log;
    RecordingSystem reader(w, log, 10, SystemAccess{}.Reads<CompX>());

    Scheduler sched(w);
    const SystemId readerId = sched.RegisterSystem(Stage::Update, reader);

    SystemAccess writerAccess = SystemAccess{}.Writes<CompX>();
    writerAccess.before.push_back(readerId);
    RecordingSystem writer(w, log, 20, writerAccess);
    sched.RegisterSystem(Stage::Update, writer);

    ASSERT_TRUE(sched.Build().IsOk());
    EXPECT_EQ(sched.BucketCount(Stage::Update), 2u);
    ASSERT_TRUE(sched.Execute().IsOk());
    ASSERT_EQ(log.size(), 2u);
    EXPECT_EQ(log[0], 20);
    EXPECT_EQ(log[1], 10);
}

// Explicit transitive ordering can also reverse registration order for
// conflicting systems: C -> B -> A is enough to order C before A.
TEST(Scheduler, ExplicitTransitiveOrderingCanReverseConflictingRegistrationOrder) {
    World w;
    std::vector<int> log;

    Scheduler sched(w);
    RecordingSystem reader(w, log, 10, SystemAccess{}.Reads<CompX>());
    const SystemId readerId = sched.RegisterSystem(Stage::Update, reader);

    SystemAccess middleAccess;
    middleAccess.before.push_back(readerId);
    RecordingSystem middle(w, log, 20, middleAccess);
    const SystemId middleId = sched.RegisterSystem(Stage::Update, middle);

    SystemAccess writerAccess = SystemAccess{}.Writes<CompX>();
    writerAccess.before.push_back(middleId);
    RecordingSystem writer(w, log, 30, writerAccess);
    sched.RegisterSystem(Stage::Update, writer);

    ASSERT_TRUE(sched.Build().IsOk());
    EXPECT_EQ(sched.BucketCount(Stage::Update), 3u);
    ASSERT_TRUE(sched.Execute().IsOk());
    ASSERT_EQ(log.size(), 3u);
    EXPECT_EQ(log[0], 30);
    EXPECT_EQ(log[1], 20);
    EXPECT_EQ(log[2], 10);
}

// before/after referencing a system in another stage is an error.
TEST(Scheduler, CrossStageOrderingRejected) {
    World w;
    std::vector<int> log;
    Scheduler sched(w);
    RecordingSystem a(w, log, 1, SystemAccess{});
    const SystemId idA = sched.RegisterSystem(Stage::PreUpdate, a);

    SystemAccess bAccess;
    bAccess.after.push_back(idA); // idA is in a different stage
    RecordingSystem b(w, log, 2, bAccess);
    sched.RegisterSystem(Stage::Update, b);

    EXPECT_TRUE(sched.Build().IsErr());
}

// A mutual before/after cycle is detected and reported.
TEST(Scheduler, CycleDetectedReportsError) {
    World w;
    std::vector<int> log;
    Scheduler sched(w);

    // Reserve ids by registering first, then we cannot easily mutate access after
    // registration (access is snapshotted), so construct cyclic access using
    // known sequential ids: first registered = 0, second = 1.
    SystemAccess aAccess;
    aAccess.after.push_back(1); // a after b
    RecordingSystem a(w, log, 1, aAccess);

    SystemAccess bAccess;
    bAccess.after.push_back(0); // b after a  -> cycle 0 <-> 1
    RecordingSystem b(w, log, 2, bAccess);

    sched.RegisterSystem(Stage::Update, a); // id 0
    sched.RegisterSystem(Stage::Update, b); // id 1

    auto result = sched.Build();
    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(std::string(result.GetError().Message()).find("Cycle"), std::string::npos);
}

// Execute before a successful Build fails.
TEST(Scheduler, ExecuteWithoutBuildFails) {
    World w;
    std::vector<int> log;
    RecordingSystem a(w, log, 1, SystemAccess{});
    Scheduler sched(w);
    sched.RegisterSystem(Stage::Update, a);
    EXPECT_TRUE(sched.Execute().IsErr());
}

// Registering after a Build invalidates it; Execute must fail until rebuilt.
TEST(Scheduler, RegisterInvalidatesBuild) {
    World w;
    std::vector<int> log;
    RecordingSystem a(w, log, 1, SystemAccess{});
    RecordingSystem b(w, log, 2, SystemAccess{});

    Scheduler sched(w);
    sched.RegisterSystem(Stage::Update, a);
    ASSERT_TRUE(sched.Build().IsOk());
    sched.RegisterSystem(Stage::Update, b); // invalidates
    EXPECT_TRUE(sched.Execute().IsErr());
    ASSERT_TRUE(sched.Build().IsOk());
    EXPECT_TRUE(sched.Execute().IsOk());
}

// Stages execute in fixed order regardless of registration order.
TEST(Scheduler, StagesExecuteInFixedOrder) {
    World w;
    std::vector<int> log;
    RecordingSystem endFrame(w, log, 5, SystemAccess{});
    RecordingSystem preUpdate(w, log, 1, SystemAccess{});

    Scheduler sched(w);
    // Register EndFrame first, PreUpdate second.
    sched.RegisterSystem(Stage::EndFrame, endFrame);
    sched.RegisterSystem(Stage::PreUpdate, preUpdate);
    ASSERT_TRUE(sched.Build().IsOk());
    ASSERT_TRUE(sched.Execute().IsOk());

    ASSERT_EQ(log.size(), 2u);
    EXPECT_EQ(log[0], 1); // PreUpdate runs before EndFrame
    EXPECT_EQ(log[1], 5);
}

// Deterministic bucketing: building twice yields identical bucket contents.
TEST(Scheduler, DeterministicBuckets) {
    World w;
    std::vector<int> log;
    RecordingSystem a(w, log, 1, SystemAccess{}.Writes<CompX>());
    RecordingSystem b(w, log, 2, SystemAccess{}.Reads<CompX>());
    RecordingSystem c(w, log, 3, SystemAccess{}.Reads<CompY>());

    Scheduler sched(w);
    sched.RegisterSystem(Stage::Update, a);
    sched.RegisterSystem(Stage::Update, b);
    sched.RegisterSystem(Stage::Update, c);

    ASSERT_TRUE(sched.Build().IsOk());
    const auto bucket0 = sched.BucketSystems(Stage::Update, 0);
    const auto bucket1 = sched.BucketSystems(Stage::Update, 1);

    ASSERT_TRUE(sched.Build().IsOk());
    EXPECT_EQ(sched.BucketSystems(Stage::Update, 0), bucket0);
    EXPECT_EQ(sched.BucketSystems(Stage::Update, 1), bucket1);
}

// ── ECB sync-point integration ──

namespace {

// A system that records a failing structural command (destroy an already-dead
// entity) into the scheduler-owned ECB and requires a sync point.
class FailingEcbSystem : public System {
  public:
    FailingEcbSystem(World& world, ECB& ecb, EntityHandle dead)
        : System(world), ecb_(ecb), dead_(dead) {}

    void OnUpdate() override { (void)ecb_.DestroyEntity(dead_); }

    [[nodiscard]] auto DeclareAccess() const -> SystemAccess override {
        SystemAccess access;
        access.requiresSyncPoint = true;
        return access;
    }

  private:
    ECB& ecb_;
    EntityHandle dead_;
};

class TrailingSystem : public System {
  public:
    TrailingSystem(World& world, bool& ran) : System(world), ran_(ran) {}
    void OnUpdate() override { ran_ = true; }
    [[nodiscard]] auto DeclareAccess() const -> SystemAccess override {
        SystemAccess access;
        access.after.push_back(0); // run after the failing system (id 0)
        return access;
    }

  private:
    bool& ran_;
};

} // namespace

// A sync-point ECB playback failure stops the run and is reported; subsequent
// systems do not execute.
TEST(Scheduler, SyncPointPlaybackFailureStopsRun) {
    World w;
    auto dead = w.CreateEntity();
    (void)w.DestroyEntity(dead);

    Scheduler sched(w);
    FailingEcbSystem failing(w, sched.GetECB(), dead);
    bool trailingRan = false;
    TrailingSystem trailing(w, trailingRan);

    sched.RegisterSystem(Stage::Update, failing);  // id 0
    sched.RegisterSystem(Stage::Update, trailing); // id 1, after id 0
    ASSERT_TRUE(sched.Build().IsOk());

    auto result = sched.Execute();
    EXPECT_TRUE(result.IsErr());
    EXPECT_FALSE(trailingRan); // halted at the failed sync point
}

// ── ECB success-path boundaries ──

namespace {

// Records a deferred entity creation; optionally forces a sync point at the end
// of its bucket.
class EcbCreateSystem : public System {
  public:
    EcbCreateSystem(World& world, ECB& ecb, bool requiresSyncPoint)
        : System(world), ecb_(ecb), requiresSyncPoint_(requiresSyncPoint) {}

    void OnUpdate() override { (void)ecb_.CreateEntity(); }

    [[nodiscard]] auto DeclareAccess() const -> SystemAccess override {
        SystemAccess access = SystemAccess{}.Writes<CompX>();
        access.requiresSyncPoint = requiresSyncPoint_;
        return access;
    }

  private:
    ECB& ecb_;
    bool requiresSyncPoint_ = false;
};

class EntityCountObserver : public System {
  public:
    EntityCountObserver(World& world, std::size_t& observed, SystemAccess access)
        : System(world), observed_(observed), access_(std::move(access)) {}

    void OnUpdate() override { observed_ = world_.GetEntityCount(); }

    [[nodiscard]] auto DeclareAccess() const -> SystemAccess override { return access_; }

  private:
    std::size_t& observed_;
    SystemAccess access_;
};

} // namespace

// A sync point at the end of a bucket plays the recorded ECB commands back
// before the next bucket runs.
TEST(Scheduler, SyncPointPlaybackIsVisibleToLaterBuckets) {
    World w;
    const std::size_t countBefore = w.GetEntityCount();
    std::size_t observedByLaterBucket = 0;

    Scheduler sched(w);
    EcbCreateSystem recorder(w, sched.GetECB(), true);
    EntityCountObserver observer(w, observedByLaterBucket, SystemAccess{}.Reads<CompX>());
    sched.RegisterSystem(Stage::Update, recorder);
    sched.RegisterSystem(Stage::Update, observer);
    ASSERT_TRUE(sched.Build().IsOk());
    ASSERT_EQ(sched.BucketCount(Stage::Update), 2u);

    ASSERT_TRUE(sched.Execute().IsOk());

    EXPECT_EQ(observedByLaterBucket, countBefore + 1);
    EXPECT_EQ(w.GetEntityCount(), countBefore + 1);
}

// Without a sync point, recorded ECB commands stay invisible to every
// remaining bucket of the frame and are only applied by the end-of-frame flush.
TEST(Scheduler, EcbCommandsWithoutSyncPointAreNotVisibleUntilFrameEnd) {
    World w;
    const std::size_t countBefore = w.GetEntityCount();
    std::size_t observedInOwnBucket = 0;
    std::size_t observedByLaterBucket = 0;

    Scheduler sched(w);
    EcbCreateSystem recorder(w, sched.GetECB(), false);
    EntityCountObserver sameBucket(w, observedInOwnBucket, SystemAccess{});
    EntityCountObserver laterBucket(w, observedByLaterBucket, SystemAccess{}.Reads<CompX>());
    const SystemId recorderId = sched.RegisterSystem(Stage::Update, recorder);
    const SystemId sameBucketId = sched.RegisterSystem(Stage::Update, sameBucket);
    const SystemId laterBucketId = sched.RegisterSystem(Stage::Update, laterBucket);
    ASSERT_TRUE(sched.Build().IsOk());
    ASSERT_EQ(sched.BucketCount(Stage::Update), 2u);
    EXPECT_EQ(sched.BucketSystems(Stage::Update, 0),
              (std::vector<SystemId>{recorderId, sameBucketId}));
    EXPECT_EQ(sched.BucketSystems(Stage::Update, 1), (std::vector<SystemId>{laterBucketId}));

    ASSERT_TRUE(sched.Execute().IsOk());

    EXPECT_EQ(observedInOwnBucket, countBefore);
    EXPECT_EQ(observedByLaterBucket, countBefore);
    EXPECT_EQ(w.GetEntityCount(), countBefore + 1);
}
