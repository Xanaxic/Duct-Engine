// tests/unit/application/test_render_path_factory.cpp
//
// Unit tests for the ApplicationDesc::RenderPathFactory dispatch logic and the
// built-in CreateRenderPath function.
//
// These tests exercise:
//   1. Legacy built-in demo modes → Err(InvalidData)
//   2. Unknown mode → Err(InvalidData)
//   3. External factory returning Err → that Err is propagated
//   4. Invalid owned paths cannot form a runtime contract
//   5. External factory returning a valid contract → path and service profile are preserved
//   6. Render-path shutdown carries the Application-owned disposition
//
// Tests 1–2 call CreateRenderPath() directly via the internal header.
// Tests 3–5 call ResolveRenderPath() which is the real dispatch code used by
// Application::Create.  This ensures that the contract tests exercise the
// actual production code path, not a hand-copied duplicate.

#include "engine/application/application.h"
#include "engine/application/create_render_path.h"
#include "engine/application/engine_context.h"
#include "engine/application/render_path.h"
#include "engine/application/render_path_runtime_contract.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"

#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

using namespace duct::app;
using namespace duct;

namespace {

// Minimal null EngineContext — invalid-mode tests never dereference these.
EngineContext NullContext() {
    return EngineContext{};
}

RenderPathCreateContext MakeMinimalRenderPathCreateContext(EngineContext& engine) {
    return RenderPathCreateContext{
        .engine = engine,
        .shaderDirectory = {},
        .startupGates = {},
    };
}

// A minimal concrete IRenderPath for factory tests that require a real path.
class FakeRenderPath final : public IRenderPath {
  public:
    auto Name() const noexcept -> std::string_view override { return "fake"; }
    auto Tick(EngineContext&) -> Result<void> override { return Result<void>::Ok(); }
    auto BuildFrameGraph(RenderPathFrameContext&) -> Result<void> override {
        return Result<void>::Ok();
    }
    void OnFramebufferResized(EngineContext&, std::uint32_t, std::uint32_t) override {}
    void Shutdown(RenderPathShutdownContext context) override {
        shutdownDisposition = context.disposition;
    }

    std::optional<RenderPathShutdownDisposition> shutdownDisposition;
};

class FakeSupplementalRenderPath final : public IRenderPath, public ISupplementalPresentationPath {
  public:
    auto Name() const noexcept -> std::string_view override { return "fake-supplemental"; }
    auto Tick(EngineContext&) -> Result<void> override { return Result<void>::Ok(); }
    auto BuildFrameGraph(RenderPathFrameContext&) -> Result<void> override {
        return Result<void>::Ok();
    }
    void OnFramebufferResized(EngineContext&, std::uint32_t, std::uint32_t) override {}
    void Shutdown(RenderPathShutdownContext) override {}
    bool OwnsSupplementalWindow(platform::WindowId) const noexcept override { return false; }
    auto CollectPresentationTargets(EngineContext&)
        -> Result<std::vector<rhi::PresentationTargetHandle>> override {
        return Result<std::vector<rhi::PresentationTargetHandle>>::Ok({});
    }
    auto OnSupplementalPresentationFrameResult(EngineContext&,
                                               const SupplementalPresentationFrameResult&)
        -> Result<void> override {
        return Result<void>::Ok();
    }
    auto ServiceSupplementalPresentationRetirementsAtSafePoint(EngineContext&)
        -> Result<void> override {
        return Result<void>::Ok();
    }
};

} // namespace

static_assert(std::is_move_constructible_v<RenderPathRuntimeContract>);
static_assert(std::is_move_assignable_v<RenderPathRuntimeContract>);
static_assert(!std::is_copy_constructible_v<RenderPathRuntimeContract>);
static_assert(!std::is_copy_assignable_v<RenderPathRuntimeContract>);
static_assert(std::is_move_constructible_v<RenderPathCreateContext>);
static_assert(!std::is_copy_constructible_v<RenderPathCreateContext>);
static_assert(!std::is_copy_assignable_v<RenderPathCreateContext>);

TEST(RenderPathRuntimeContract, RejectsNullLabOrTestPath) {
    auto contract = RenderPathRuntimeContract::CreateLabOrTest(std::unique_ptr<FakeRenderPath>{});

    ASSERT_TRUE(contract.IsErr());
    EXPECT_EQ(contract.GetError().Code(), ErrorCode::InvalidData);
}

TEST(RenderPathRuntimeContract, OwnsLabOrTestPathWithoutOptionalServices) {
    auto contract = RenderPathRuntimeContract::CreateLabOrTest(std::make_unique<FakeRenderPath>());

    ASSERT_TRUE(contract.IsOk()) << contract.GetError().Message();
    auto runtime = std::move(contract).Unwrap();
    EXPECT_EQ(runtime.Path().Name(), "fake");
    EXPECT_TRUE(std::holds_alternative<LabOrTestFrameServices>(runtime.Services()));
    EXPECT_EQ(runtime.SupplementalPresentation(), nullptr);
}

TEST(RenderPathRuntimeContract, CapturesSupplementalCapabilityAtCreationTime) {
    auto path = std::make_unique<FakeSupplementalRenderPath>();
    auto* expectedCapability = static_cast<ISupplementalPresentationPath*>(path.get());

    auto contract = RenderPathRuntimeContract::CreateLabOrTest(std::move(path));

    ASSERT_TRUE(contract.IsOk());
    auto runtime = std::move(contract).Unwrap();
    EXPECT_EQ(runtime.SupplementalPresentation(), expectedCapability);
}

TEST(RenderPathShutdownContract, CarriesApplicationOwnedDisposition) {
    FakeRenderPath path;
    EngineContext engine;

    path.Shutdown(RenderPathShutdownContext{engine, RenderPathShutdownDisposition::StartupFailed});

    ASSERT_TRUE(path.shutdownDisposition.has_value());
    EXPECT_EQ(*path.shutdownDisposition, RenderPathShutdownDisposition::StartupFailed);
}

// ─────────────────────────────────────────────────────────────────────────────
// CreateRenderPath: built-in mode dispatch
// ─────────────────────────────────────────────────────────────────────────────

TEST(RenderPathFactory, LegacyBuiltInDemoModesReturnErrInvalidData) {
    auto ctx = NullContext();
    for (const std::string mode : {"clear", "triangle", "textured_quad"}) {
        auto result = CreateRenderPath(mode, MakeMinimalRenderPathCreateContext(ctx));
        ASSERT_TRUE(result.IsErr()) << mode << " must not be a production built-in mode";
        EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    }
}

TEST(RenderPathFactory, UnknownModeReturnsErrInvalidData) {
    auto ctx = NullContext();
    auto result = CreateRenderPath("does_not_exist", MakeMinimalRenderPathCreateContext(ctx));
    ASSERT_TRUE(result.IsErr()) << "unknown mode must return Err";
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData)
        << "unknown mode must return InvalidData, not a silent nullptr fallback";
}

TEST(RenderPathFactory, UnknownModeErrorMessageContainsModeName) {
    auto ctx = NullContext();
    auto result = CreateRenderPath("my_custom_mode_xyz", MakeMinimalRenderPathCreateContext(ctx));
    ASSERT_TRUE(result.IsErr());
    const std::string msg(result.GetError().Message());
    EXPECT_NE(msg.find("my_custom_mode_xyz"), std::string::npos)
        << "error message should include the rejected mode name; got: " << msg;
}

// ─────────────────────────────────────────────────────────────────────────────
// ResolveRenderPath: factory dispatch — calls the REAL production dispatch
// function extracted from Application::Create.
// ─────────────────────────────────────────────────────────────────────────────

TEST(RenderPathFactoryDispatch, EmptyFactoryFallsThrough_LegacyModeReturnsErr) {
    auto ctx = NullContext();
    auto result = ResolveRenderPath({}, "clear", MakeMinimalRenderPathCreateContext(ctx));
    ASSERT_TRUE(result.IsErr()) << "legacy mode must not resolve to a production render path";
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(RenderPathFactoryDispatch, EmptyFactoryFallsThrough_UnknownMode) {
    // An empty factory with an unknown mode delegates to CreateRenderPath,
    // which must return Err(InvalidData) — no silent clear fallback.
    auto ctx = NullContext();
    auto result = ResolveRenderPath({}, "no_such_mode", MakeMinimalRenderPathCreateContext(ctx));
    ASSERT_TRUE(result.IsErr()) << "empty factory with unknown mode must return Err";
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(RenderPathFactoryDispatch, FactoryErrIsPropagated) {
    RenderPathFactory factory = [](RenderPathCreateContext) -> Result<RenderPathRuntimeContract> {
        return Result<RenderPathRuntimeContract>::Err(ErrorCode::InvalidData,
                                                      "factory intentional failure",
                                                      duct::ErrorSubsystem::Application);
    };
    auto ctx = NullContext();
    auto result =
        ResolveRenderPath(std::move(factory), "scene", MakeMinimalRenderPathCreateContext(ctx));
    ASSERT_TRUE(result.IsErr()) << "factory Err must propagate";
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(std::string(result.GetError().Message()).find("intentional failure"),
              std::string::npos);
}

TEST(RenderPathFactoryDispatch, FactoryCannotReturnContractForNullPath) {
    RenderPathFactory factory = [](RenderPathCreateContext) -> Result<RenderPathRuntimeContract> {
        return RenderPathRuntimeContract::CreateLabOrTest(std::unique_ptr<FakeRenderPath>{});
    };
    auto ctx = NullContext();
    auto result =
        ResolveRenderPath(std::move(factory), "scene", MakeMinimalRenderPathCreateContext(ctx));
    ASSERT_TRUE(result.IsErr()) << "a null owned path must not form a runtime contract";
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData)
        << "a null owned path must produce InvalidData, not a silent fallback";
}

TEST(RenderPathFactoryDispatch, FactoryValidContractIsUsed) {
    RenderPathFactory factory = [](RenderPathCreateContext) -> Result<RenderPathRuntimeContract> {
        return RenderPathRuntimeContract::CreateLabOrTest(std::make_unique<FakeRenderPath>());
    };
    auto ctx = NullContext();
    auto result =
        ResolveRenderPath(std::move(factory), "scene", MakeMinimalRenderPathCreateContext(ctx));
    ASSERT_TRUE(result.IsOk()) << "factory returning a valid contract must succeed";
    auto contract = std::move(result).Unwrap();
    EXPECT_EQ(contract.Path().Name(), "fake");
    EXPECT_TRUE(std::holds_alternative<LabOrTestFrameServices>(contract.Services()));
}

TEST(RenderPathFactoryDispatch, MoveOnlyStartupWriterMustBeConsumedBeforeFactoryReturn) {
    std::vector<StartupGateSpec> plan;
    plan.push_back(StartupGateSpec{.id = StartupGateId::Parse("editor.create_path").Unwrap()});
    auto transactionResult = StartupTransaction::Create(plan, nullptr);
    ASSERT_TRUE(transactionResult.IsOk()) << transactionResult.GetError().Message();
    auto transaction = std::move(transactionResult).Unwrap();
    auto writerResult = transaction->CreateGateWriter(plan);
    ASSERT_TRUE(writerResult.IsOk()) << writerResult.GetError().Message();

    RenderPathFactory factory =
        [](RenderPathCreateContext context) -> Result<RenderPathRuntimeContract> {
        if (!context.startupGates.has_value()) {
            return Result<RenderPathRuntimeContract>::Err(
                ErrorCode::InvalidData, "factory did not receive startup gate writer",
                ErrorSubsystem::Application);
        }
        auto gate = StartupGateId::Parse("editor.create_path");
        if (gate.IsErr()) {
            return Result<RenderPathRuntimeContract>::Err(std::move(gate).TakeError());
        }
        auto begin = context.startupGates->BeginGate(gate.Unwrap());
        if (begin.IsErr()) {
            return Result<RenderPathRuntimeContract>::Err(std::move(begin).TakeError());
        }
        auto complete = context.startupGates->CompleteGate();
        if (complete.IsErr()) {
            return Result<RenderPathRuntimeContract>::Err(std::move(complete).TakeError());
        }
        return RenderPathRuntimeContract::CreateLabOrTest(std::make_unique<FakeRenderPath>());
    };

    auto ctx = NullContext();
    auto result = ResolveRenderPath(factory, "scene",
                                    RenderPathCreateContext{
                                        .engine = ctx,
                                        .shaderDirectory = {},
                                        .startupGates = std::move(writerResult).Unwrap(),
                                    });

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(transaction->ValidateGateSegmentCompleted(plan).IsOk());
}
