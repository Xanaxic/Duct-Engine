// tests/unit/application/test_render_path_factory.cpp
//
// Unit tests for the ApplicationDesc::RenderPathFactory dispatch logic and the
// built-in CreateRenderPath function.
//
// These tests exercise:
//   1. Legacy built-in demo modes → Err(InvalidData)
//   2. Unknown mode → Err(InvalidData)
//   3. External factory returning Err → that Err is propagated
//   4. External factory returning Ok(nullptr) → InvalidData (not a silent fallback)
//   5. External factory returning a valid path → path is used directly
//
// Tests 1–2 call CreateRenderPath() directly via the internal header.
// Tests 3–5 call ResolveRenderPath() which is the real dispatch code used by
// Application::Create.  This ensures that the contract tests exercise the
// actual production code path, not a hand-copied duplicate.

#include "engine/application/application.h"
#include "engine/application/create_render_path.h"
#include "engine/application/engine_context.h"
#include "engine/application/render_path.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"

#include <gtest/gtest.h>
#include <memory>
#include <string>

using namespace duct::app;
using namespace duct;

namespace {

// Minimal null EngineContext — invalid-mode tests never dereference these.
EngineContext NullContext() {
    return EngineContext{};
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
    void Shutdown(EngineContext&) override {}
};

} // namespace

// ─────────────────────────────────────────────────────────────────────────────
// CreateRenderPath: built-in mode dispatch
// ─────────────────────────────────────────────────────────────────────────────

TEST(RenderPathFactory, LegacyBuiltInDemoModesReturnErrInvalidData) {
    auto ctx = NullContext();
    for (const std::string mode : {"clear", "triangle", "textured_quad"}) {
        auto result = CreateRenderPath(mode, ctx, "");
        ASSERT_TRUE(result.IsErr()) << mode << " must not be a production built-in mode";
        EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    }
}

TEST(RenderPathFactory, UnknownModeReturnsErrInvalidData) {
    auto ctx = NullContext();
    auto result = CreateRenderPath("does_not_exist", ctx, "");
    ASSERT_TRUE(result.IsErr()) << "unknown mode must return Err";
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData)
        << "unknown mode must return InvalidData, not a silent nullptr fallback";
}

TEST(RenderPathFactory, UnknownModeErrorMessageContainsModeName) {
    auto ctx = NullContext();
    auto result = CreateRenderPath("my_custom_mode_xyz", ctx, "");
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
    auto result = ResolveRenderPath({}, "clear", ctx, "");
    ASSERT_TRUE(result.IsErr()) << "legacy mode must not resolve to a production render path";
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(RenderPathFactoryDispatch, EmptyFactoryFallsThrough_UnknownMode) {
    // An empty factory with an unknown mode delegates to CreateRenderPath,
    // which must return Err(InvalidData) — no silent clear fallback.
    auto ctx = NullContext();
    auto result = ResolveRenderPath({}, "no_such_mode", ctx, "");
    ASSERT_TRUE(result.IsErr()) << "empty factory with unknown mode must return Err";
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(RenderPathFactoryDispatch, FactoryErrIsPropagated) {
    RenderPathFactory factory = [](EngineContext&,
                                   const std::string&) -> Result<std::unique_ptr<IRenderPath>> {
        return Result<std::unique_ptr<IRenderPath>>::Err(ErrorCode::InvalidData,
                                                         "factory intentional failure",
                                                         duct::ErrorSubsystem::Application);
    };
    auto ctx = NullContext();
    auto result = ResolveRenderPath(std::move(factory), "scene", ctx, "");
    ASSERT_TRUE(result.IsErr()) << "factory Err must propagate";
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(std::string(result.GetError().Message()).find("intentional failure"),
              std::string::npos);
}

TEST(RenderPathFactoryDispatch, FactoryOkNullptrBecomesInvalidData) {
    // A factory that returns Ok(nullptr) is a configuration error — not a
    // silent clear-only fallback.
    RenderPathFactory factory = [](EngineContext&,
                                   const std::string&) -> Result<std::unique_ptr<IRenderPath>> {
        return Result<std::unique_ptr<IRenderPath>>::Ok(nullptr);
    };
    auto ctx = NullContext();
    auto result = ResolveRenderPath(std::move(factory), "scene", ctx, "");
    ASSERT_TRUE(result.IsErr()) << "factory Ok(nullptr) must become an Err";
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData)
        << "factory Ok(nullptr) must produce InvalidData, not silent clear fallback";
}

TEST(RenderPathFactoryDispatch, FactoryValidPathIsUsed) {
    RenderPathFactory factory = [](EngineContext&,
                                   const std::string&) -> Result<std::unique_ptr<IRenderPath>> {
        return Result<std::unique_ptr<IRenderPath>>::Ok(std::make_unique<FakeRenderPath>());
    };
    auto ctx = NullContext();
    auto result = ResolveRenderPath(std::move(factory), "scene", ctx, "");
    ASSERT_TRUE(result.IsOk()) << "factory returning valid path must succeed";
    ASSERT_NE(result.Unwrap(), nullptr) << "returned render path must not be null";
    EXPECT_EQ(result.Unwrap()->Name(), "fake");
}
