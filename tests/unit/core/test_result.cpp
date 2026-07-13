#include "engine/core/error/result.h"
#include "engine/core/error/result_macros.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <string_view>

namespace {

auto MakeValue(bool fail) -> duct::Result<std::unique_ptr<int>> {
    if (fail) {
        return duct::Result<std::unique_ptr<int>>::Err(duct::ErrorCode::InvalidData, "value failed",
                                                       duct::ErrorSubsystem::Core);
    }
    return duct::Result<std::unique_ptr<int>>::Ok(std::make_unique<int>(41));
}

auto PropagateVoid(bool fail) -> duct::Result<void> {
    const auto operation = [fail]() -> duct::Result<void> {
        if (fail) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidState, "void failed",
                                           duct::ErrorSubsystem::Core);
        }
        return duct::Result<void>::Ok();
    };
    DUCT_TRY(operation());
    return duct::Result<void>::Ok();
}

auto PropagateValue(bool fail) -> duct::Result<int> {
    DUCT_TRY_ASSIGN(auto value, MakeValue(fail));
    return duct::Result<int>::Ok(*value + 1);
}

auto PropagateWithNamedContext() -> duct::Result<int> {
    auto source = MakeValue(true);
    return duct::PropagateError(std::move(source).TakeError(), "loading test value");
}

} // namespace

TEST(Result, StoresOkValue) {
    auto okResult = duct::Result<int>::Ok(42);

    ASSERT_TRUE(okResult.IsOk());
    EXPECT_FALSE(okResult.IsErr());
    EXPECT_EQ(okResult.Unwrap(), 42);
}

TEST(Result, StoresErrorCodeAndMessage) {
    auto errorResult = duct::Result<int>::Err(duct::ErrorCode::OutOfMemory, "out of memory",
                                              duct::ErrorSubsystem::Core);

    ASSERT_TRUE(errorResult.IsErr());
    EXPECT_FALSE(errorResult.IsOk());
    EXPECT_EQ(errorResult.GetError().Code(), duct::ErrorCode::OutOfMemory);
    EXPECT_EQ(errorResult.GetError().Message(), std::string_view("out of memory"));
}

TEST(ResultVoid, StoresOkState) {
    auto okVoid = duct::Result<void>::Ok();

    ASSERT_TRUE(okVoid.IsOk());
    okVoid.Unwrap();
}

TEST(ResultVoid, StoresErrorCodeAndMessage) {
    auto errorVoid = duct::Result<void>::Err(duct::ErrorCode::FileNotFound, "missing",
                                             duct::ErrorSubsystem::Core);

    ASSERT_TRUE(errorVoid.IsErr());
    EXPECT_EQ(errorVoid.GetError().Code(), duct::ErrorCode::FileNotFound);
    EXPECT_EQ(errorVoid.GetError().Message(), std::string_view("missing"));
}

TEST(Result, StoresMoveOnlyValueWithoutConstructingErrorState) {
    auto result = MakeValue(false);

    ASSERT_TRUE(result.IsOk());
    auto value = std::move(result).Unwrap();
    ASSERT_NE(value, nullptr);
    EXPECT_EQ(*value, 41);
}

TEST(Result, StoresStructuredErrorMetadata) {
    duct::Error error(
        duct::ErrorCode::BackendFailure, "vkCreateDevice failed", duct::ErrorSubsystem::Rendering,
        duct::NativeErrorCode{.domain = duct::NativeErrorDomain::Vulkan, .value = -4});
    auto result = duct::Result<int>::Err(std::move(error));

    ASSERT_TRUE(result.IsErr());
    const duct::Error& stored = result.GetError();
    EXPECT_EQ(stored.Code(), duct::ErrorCode::BackendFailure);
    EXPECT_EQ(stored.Subsystem(), duct::ErrorSubsystem::Rendering);
    ASSERT_TRUE(stored.NativeCode().has_value());
    EXPECT_EQ(stored.NativeCode()->domain, duct::NativeErrorDomain::Vulkan);
    EXPECT_EQ(stored.NativeCode()->value, -4);
    EXPECT_FALSE(std::string_view(stored.Origin().function_name()).empty());
}

TEST(Result, PreservesContextAndRelatedErrors) {
    duct::Error related(duct::ErrorCode::InvalidState, "cleanup failed",
                        duct::ErrorSubsystem::Rendering);
    duct::Error error(duct::ErrorCode::DeviceLost, "submit failed",
                      duct::ErrorSubsystem::Rendering);
    error = std::move(error).WithContext("RenderOneFrame").WithRelated(std::move(related));

    ASSERT_EQ(error.Contexts().size(), 1U);
    EXPECT_EQ(error.Contexts()[0].message, "RenderOneFrame");
    ASSERT_EQ(error.RelatedErrors().size(), 1U);
    EXPECT_EQ(error.RelatedErrors()[0].Code(), duct::ErrorCode::InvalidState);

    const std::string formatted = duct::FormatError(error);
    EXPECT_NE(formatted.find("RenderOneFrame"), std::string::npos);
    EXPECT_NE(formatted.find("DeviceLost"), std::string::npos);
    EXPECT_NE(formatted.find("cleanup failed"), std::string::npos);
}

TEST(Result, TryPropagatesVoidErrorWithLocation) {
    auto result = PropagateVoid(true);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidState);
    ASSERT_EQ(result.GetError().Contexts().size(), 1U);
    EXPECT_FALSE(result.GetError().Contexts()[0].location.function_name()[0] == '\0');
}

TEST(Result, TryAssignPropagatesAcrossResultTypes) {
    auto ok = PropagateValue(false);
    ASSERT_TRUE(ok.IsOk());
    EXPECT_EQ(ok.Unwrap(), 42);

    auto failed = PropagateValue(true);
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(failed.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(failed.GetError().Message(), "value failed");
    ASSERT_EQ(failed.GetError().Contexts().size(), 1U);
}

TEST(Result, PropagationHelperAddsNamedContextAcrossResultTypes) {
    auto result = PropagateWithNamedContext();

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    ASSERT_EQ(result.GetError().Contexts().size(), 1U);
    EXPECT_EQ(result.GetError().Contexts()[0].message, "loading test value");
}

TEST(ErrorCode, ExistingNumericValuesRemainStable) {
    EXPECT_EQ(static_cast<std::uint32_t>(duct::ErrorCode::Unknown), 0U);
    EXPECT_EQ(static_cast<std::uint32_t>(duct::ErrorCode::JobExecutionFailed), 34U);
    EXPECT_EQ(static_cast<std::uint32_t>(duct::ErrorCode::NotInitialized), 35U);
    EXPECT_EQ(static_cast<std::uint32_t>(duct::ErrorCode::SwapchainOutOfDate), 39U);
}

TEST(ErrorSubsystem, NumericValuesRemainStable) {
    EXPECT_EQ(static_cast<std::uint8_t>(duct::ErrorSubsystem::Unspecified), 0U);
    EXPECT_EQ(static_cast<std::uint8_t>(duct::ErrorSubsystem::Core), 1U);
    EXPECT_EQ(static_cast<std::uint8_t>(duct::ErrorSubsystem::IO), 2U);
    EXPECT_EQ(static_cast<std::uint8_t>(duct::ErrorSubsystem::Memory), 3U);
    EXPECT_EQ(static_cast<std::uint8_t>(duct::ErrorSubsystem::Jobs), 4U);
    EXPECT_EQ(static_cast<std::uint8_t>(duct::ErrorSubsystem::Platform), 5U);
    EXPECT_EQ(static_cast<std::uint8_t>(duct::ErrorSubsystem::ECS), 6U);
    EXPECT_EQ(static_cast<std::uint8_t>(duct::ErrorSubsystem::Serialization), 7U);
    EXPECT_EQ(static_cast<std::uint8_t>(duct::ErrorSubsystem::Asset), 8U);
    EXPECT_EQ(static_cast<std::uint8_t>(duct::ErrorSubsystem::Resource), 9U);
    EXPECT_EQ(static_cast<std::uint8_t>(duct::ErrorSubsystem::Rendering), 10U);
    EXPECT_EQ(static_cast<std::uint8_t>(duct::ErrorSubsystem::Editor), 11U);
    EXPECT_EQ(static_cast<std::uint8_t>(duct::ErrorSubsystem::Networking), 12U);
    EXPECT_EQ(static_cast<std::uint8_t>(duct::ErrorSubsystem::Tooling), 13U);
    EXPECT_EQ(static_cast<std::uint8_t>(duct::ErrorSubsystem::Application), 14U);
}

TEST(ErrorSubsystem, ApplicationHasStableName) {
    EXPECT_EQ(duct::ErrorSubsystemName(duct::ErrorSubsystem::Application), "Application");
}
