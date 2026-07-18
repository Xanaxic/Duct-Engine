#include "engine/ecs/simulation_domain.h"

#include "engine/core/error/error_code.h"
#include "engine/core/time/simulation_step.h"
#include "engine/ecs/system.h"
#include "engine/ecs/world.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <utility>

using duct::ErrorCode;
using duct::Result;
using duct::ecs::SimulationDomain;
using duct::ecs::Stage;
using duct::ecs::System;
using duct::ecs::SystemAccess;
using duct::ecs::SystemId;
using duct::ecs::World;
using duct::time::SimulationStep;

namespace {

struct TestResource {};

class ReadStepSystem final : public System {
  public:
    ReadStepSystem(World& world, float& observedDt, std::uint64_t& observedTick)
        : System(world), observedDt_(observedDt), observedTick_(observedTick) {}

    void OnUpdate() override {
        auto stepResult = world_.GetSingleton<SimulationStep>();
        ASSERT_TRUE(stepResult.IsOk());
        const SimulationStep& step = stepResult.Unwrap().get();
        observedDt_ = step.fixedDeltaSeconds;
        observedTick_ = step.tick;
    }

    [[nodiscard]] auto DeclareAccess() const -> SystemAccess override {
        return SystemAccess{}.ReadsResource<SimulationStep>();
    }

  private:
    float& observedDt_;
    std::uint64_t& observedTick_;
};

class NoopSystem final : public System {
  public:
    explicit NoopSystem(World& world, SystemAccess access = {}) : System(world), access_(access) {}

    void OnUpdate() override {}

    [[nodiscard]] auto DeclareAccess() const -> SystemAccess override { return access_; }

  private:
    SystemAccess access_;
};

class ErrorSystem final : public System {
  public:
    ErrorSystem(World& world, std::string message) : System(world), message_(std::move(message)) {}

    void OnUpdate() override {}

    [[nodiscard]] auto DeclareAccess() const -> SystemAccess override { return {}; }

    [[nodiscard]] auto LastError() const -> Result<void> override {
        return Result<void>::Err(ErrorCode::InvalidData, message_, duct::ErrorSubsystem::ECS);
    }

  private:
    std::string message_;
};

} // namespace

TEST(SimulationDomain, StepPublishesFixedDtAndTickBeforeSystemsRun) {
    World world;
    float observedDt = 0.0F;
    std::uint64_t observedTick = 0;
    ReadStepSystem reader(world, observedDt, observedTick);

    SimulationDomain domain(world);
    (void)domain.RegisterSystem(Stage::Update, reader);
    ASSERT_TRUE(domain.Build().IsOk());

    ASSERT_TRUE(domain.Step(1.0F / 30.0F, 9).IsOk());
    EXPECT_FLOAT_EQ(observedDt, 1.0F / 30.0F);
    EXPECT_EQ(observedTick, 9U);
}

TEST(SimulationDomain, StepDoesNotOverwriteInterpolationAlpha) {
    World world;
    auto& step = world.GetOrCreateSingleton<SimulationStep>();
    step.interpolationAlpha = 0.75F;

    NoopSystem noop(world, SystemAccess{}.ReadsResource<SimulationStep>());
    SimulationDomain domain(world);
    (void)domain.RegisterSystem(Stage::Update, noop);
    ASSERT_TRUE(domain.Build().IsOk());

    ASSERT_TRUE(domain.Step(1.0F / 60.0F, 12).IsOk());
    auto afterResult = world.GetSingleton<SimulationStep>();
    ASSERT_TRUE(afterResult.IsOk());
    const SimulationStep& after = afterResult.Unwrap().get();
    EXPECT_FLOAT_EQ(after.fixedDeltaSeconds, 1.0F / 60.0F);
    EXPECT_EQ(after.tick, 12U);
    EXPECT_FLOAT_EQ(after.interpolationAlpha, 0.75F);
}

TEST(SimulationDomain, BuildPropagatesSchedulerErrors) {
    World world;

    SystemAccess firstAccess;
    firstAccess.after.push_back(1);
    NoopSystem first(world, firstAccess);

    SystemAccess secondAccess;
    secondAccess.after.push_back(0);
    NoopSystem second(world, secondAccess);

    SimulationDomain domain(world);
    (void)domain.RegisterSystem(Stage::Update, first);
    (void)domain.RegisterSystem(Stage::Update, second);

    auto buildResult = domain.Build();
    EXPECT_TRUE(buildResult.IsErr());
}

TEST(SimulationDomain, StepPropagatesSchedulerExecuteErrors) {
    World world;
    NoopSystem noop(world);
    SimulationDomain domain(world);
    (void)domain.RegisterSystem(Stage::Update, noop);

    auto stepResult = domain.Step(1.0F / 60.0F, 1);
    EXPECT_TRUE(stepResult.IsErr());
    EXPECT_EQ(stepResult.GetError().Code(), ErrorCode::InvalidData);
}

TEST(SimulationDomain, StepReturnsFirstSystemErrorInRegistrationOrder) {
    World world;
    ErrorSystem first(world, "first failure");
    ErrorSystem second(world, "second failure");

    SimulationDomain domain(world);
    (void)domain.RegisterSystem(Stage::Update, first);
    (void)domain.RegisterSystem(Stage::Update, second);
    ASSERT_TRUE(domain.Build().IsOk());

    auto stepResult = domain.Step(1.0F / 60.0F, 1);
    ASSERT_TRUE(stepResult.IsErr());
    EXPECT_EQ(stepResult.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(stepResult.GetError().Message(), "first failure");
}
