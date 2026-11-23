#include "engine/core/error/result.h"
#include "engine/core/error/result_macros.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <memory>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>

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

auto MakeConsumedValueResult() -> duct::Result<int> {
    auto result = duct::Result<int>::Err(duct::ErrorCode::InvalidState, "consumed value error",
                                         duct::ErrorSubsystem::Core);
    auto error = std::move(result).TakeError();
    (void)error;
    return result;
}

auto MakeConsumedVoidResult() -> duct::Result<void> {
    auto result = duct::Result<void>::Err(duct::ErrorCode::InvalidState, "consumed void error",
                                          duct::ErrorSubsystem::Core);
    auto error = std::move(result).TakeError();
    (void)error;
    return result;
}

template <typename ErrorType>
concept ResultErrAcceptsLvalueError = requires(ErrorType& error) { duct::Result<int>::Err(error); };

template <typename ErrorType>
concept PropagateAcceptsLvalueError = requires(ErrorType& error) { duct::PropagateError(error); };

static_assert(!ResultErrAcceptsLvalueError<duct::Error>);
static_assert(!PropagateAcceptsLvalueError<duct::Error>);

} // namespace

TEST(ErrorFormatting, SummaryKeepsOutermostActionAndNativeCodeOnOneLine) {
    const auto error =
        duct::Error(duct::ErrorCode::FileNotFound, "Missing \"D:/Projects/My Assets/mesh.bin\"",
                    duct::ErrorSubsystem::IO,
                    duct::NativeErrorCode{duct::NativeErrorDomain::Win32, 2})
            .WithContext("Reading model")
            .WithContext("Opening D:/Projects/Room.ductscene")
            .WithRelated(
                duct::Error(duct::ErrorCode::InvalidState, "related", duct::ErrorSubsystem::Core));
    const auto summary = duct::FormatErrorSummary(error);
    EXPECT_EQ(summary,
              "Opening Room.ductscene: Missing mesh.bin [IO/FileNotFound] [native=Win32:2]");
    EXPECT_EQ(summary.find("__cdecl"), std::string::npos);
    EXPECT_EQ(summary.find(" @ "), std::string::npos);
}

TEST(ErrorFormatting, DetailKeepsRelatedAndContextLocationsRelative) {
    const auto error =
        duct::Error(duct::ErrorCode::InvalidData, "Root cause", duct::ErrorSubsystem::Core)
            .WithContext("Inner operation")
            .WithContext("Outer operation")
            .WithRelated(duct::Error(duct::ErrorCode::PermissionDenied, "Cleanup rejected",
                                     duct::ErrorSubsystem::IO)
                             .WithContext("Closing file"));
    const auto detail = duct::FormatErrorDetail(error);
    EXPECT_NE(detail.find("Root cause @ tests/unit/core/test_result.cpp:"), std::string::npos);
    EXPECT_NE(detail.find("context: Outer operation @"), std::string::npos);
    EXPECT_NE(detail.find("context: Inner operation @"), std::string::npos);
    EXPECT_NE(detail.find("related:\n    [IO/PermissionDenied] Cleanup rejected"),
              std::string::npos);
    EXPECT_NE(detail.find("context: Closing file @"), std::string::npos);
    EXPECT_EQ(detail.find("__cdecl"), std::string::npos);
    EXPECT_EQ(detail.find(":/"), std::string::npos);
}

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

    auto stringErrorResult = duct::Result<std::string>::Err(duct::ErrorCode::InvalidData,
                                                            "expected", duct::ErrorSubsystem::Core);
    EXPECT_TRUE(stringErrorResult.IsErr());
    EXPECT_EQ(stringErrorResult.GetError().Message(), "expected");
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
    EXPECT_NE(result.GetError().Contexts()[0].location.function_name()[0], '\0');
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

TEST(Result, UnwrapOnErrorAborts) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";
    EXPECT_DEATH(
        {
            auto result = duct::Result<int>::Err(duct::ErrorCode::InvalidState, "failed",
                                                 duct::ErrorSubsystem::Core);
            (void)result.Unwrap();
        },
        "Fatal \\[Result\\]");
}

TEST(Result, GetErrorOnOkAborts) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";
    EXPECT_DEATH(
        {
            auto result = duct::Result<int>::Ok(42);
            (void)result.GetError();
        },
        "Fatal \\[Result\\]");
}

TEST(Result, ErrorOriginUsesTheCallingSourceLine) {
    const std::uint_least32_t expectedLine = __LINE__ + 1;
    auto result = duct::Result<int>::Err(duct::ErrorCode::InvalidData, "bad input",
                                         duct::ErrorSubsystem::Core);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Origin().line(), expectedLine);
    EXPECT_NE(std::string_view(result.GetError().Origin().file_name()).find("test_result.cpp"),
              std::string_view::npos);
}

TEST(Result, FormatsDeepContextsAndRelatedErrorsInStableOrder) {
    duct::Error nested(duct::ErrorCode::PlatformFailure, "nested cleanup",
                       duct::ErrorSubsystem::Platform);
    duct::Error firstRelated(duct::ErrorCode::InvalidState, "first cleanup",
                             duct::ErrorSubsystem::Rendering);
    firstRelated = std::move(firstRelated).WithRelated(std::move(nested));
    duct::Error secondRelated(duct::ErrorCode::BackendFailure, "second cleanup",
                              duct::ErrorSubsystem::Rendering);
    duct::Error root(duct::ErrorCode::DeviceLost, "submission failed",
                     duct::ErrorSubsystem::Rendering);
    root = std::move(root)
               .WithContext("submitting frame")
               .WithContext("rendering product frame")
               .WithRelated(std::move(firstRelated))
               .WithRelated(std::move(secondRelated));

    const std::string formatted = duct::FormatError(root);
    const auto outerContext = formatted.find("rendering product frame");
    const auto innerContext = formatted.find("submitting frame");
    const auto firstCleanup = formatted.find("first cleanup");
    const auto nestedCleanup = formatted.find("nested cleanup");
    const auto secondCleanup = formatted.find("second cleanup");
    ASSERT_NE(outerContext, std::string::npos);
    ASSERT_NE(innerContext, std::string::npos);
    ASSERT_NE(firstCleanup, std::string::npos);
    ASSERT_NE(nestedCleanup, std::string::npos);
    ASSERT_NE(secondCleanup, std::string::npos);
    EXPECT_LT(outerContext, innerContext);
    EXPECT_LT(firstCleanup, nestedCleanup);
    EXPECT_LT(nestedCleanup, secondCleanup);
}

TEST(Result, TakenErrorPreservesOwnershipAndSourceCanBeReassigned) {
    duct::Error root(duct::ErrorCode::BackendFailure, "submit failed",
                     duct::ErrorSubsystem::Rendering);
    root = std::move(root)
               .WithContext("submitting frame")
               .WithRelated(duct::Error(duct::ErrorCode::InvalidState, "cleanup failed",
                                        duct::ErrorSubsystem::Rendering));
    auto result = duct::Result<int>::Err(std::move(root));

    auto taken = std::move(result).TakeError();
    EXPECT_EQ(taken.Contexts().size(), 1U);
    EXPECT_EQ(taken.RelatedErrors().size(), 1U);

    result = duct::Result<int>::Ok(7);
    ASSERT_TRUE(result.IsOk());
    EXPECT_EQ(result.Unwrap(), 7);
}

TEST(Result, ConsumedStateRejectsEveryQueryAndAccess) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    EXPECT_DEATH({ (void)MakeConsumedValueResult().IsOk(); }, "consumed");
    EXPECT_DEATH({ (void)MakeConsumedValueResult().IsErr(); }, "consumed");
    EXPECT_DEATH({ (void)static_cast<bool>(MakeConsumedValueResult()); }, "consumed");
    EXPECT_DEATH({ (void)MakeConsumedValueResult().GetError(); }, "consumed");
    EXPECT_DEATH({ (void)MakeConsumedValueResult().Unwrap(); }, "consumed");
    EXPECT_DEATH(
        {
            auto result = MakeConsumedValueResult();
            (void)std::move(result).TakeError();
        },
        "consumed");
}

TEST(ResultVoid, ConsumedStateRejectsEveryQueryAndAccess) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    EXPECT_DEATH({ (void)MakeConsumedVoidResult().IsOk(); }, "consumed");
    EXPECT_DEATH({ (void)MakeConsumedVoidResult().IsErr(); }, "consumed");
    EXPECT_DEATH({ (void)static_cast<bool>(MakeConsumedVoidResult()); }, "consumed");
    EXPECT_DEATH({ (void)MakeConsumedVoidResult().GetError(); }, "consumed");
    EXPECT_DEATH({ MakeConsumedVoidResult().Unwrap(); }, "consumed");
    EXPECT_DEATH(
        {
            auto result = MakeConsumedVoidResult();
            (void)std::move(result).TakeError();
        },
        "consumed");
}

TEST(Result, ConsumedStateCanBeReassignedToOkAndErr) {
    auto result = MakeConsumedValueResult();

    result = duct::Result<int>::Ok(7);
    ASSERT_TRUE(result.IsOk());
    EXPECT_EQ(result.Unwrap(), 7);

    result = duct::Result<int>::Err(duct::ErrorCode::InvalidData, "replacement error",
                                    duct::ErrorSubsystem::Core);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(result.GetError().Message(), "replacement error");
}

TEST(ResultVoid, ConsumedStateCanBeReassignedToOkAndErr) {
    auto result = MakeConsumedVoidResult();

    result = duct::Result<void>::Ok();
    ASSERT_TRUE(result.IsOk());
    result.Unwrap();

    result = duct::Result<void>::Err(duct::ErrorCode::InvalidData, "replacement error",
                                     duct::ErrorSubsystem::Core);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(result.GetError().Message(), "replacement error");
}

TEST(ErrorCode, AllNumericValuesRemainStable) {
    using E = duct::ErrorCode;
    constexpr std::array expected{
        std::pair{E::Unknown, 0U},
        std::pair{E::FileNotFound, 1U},
        std::pair{E::FileCorrupted, 2U},
        std::pair{E::PermissionDenied, 3U},
        std::pair{E::DiskFull, 4U},
        std::pair{E::InvalidData, 5U},
        std::pair{E::DeviceLost, 6U},
        std::pair{E::OutOfGPUMemory, 7U},
        std::pair{E::ShaderCompilationFailed, 8U},
        std::pair{E::PipelineCreationFailed, 9U},
        std::pair{E::SwapchainCreationFailed, 10U},
        std::pair{E::OutOfMemory, 11U},
        std::pair{E::PoolExhausted, 12U},
        std::pair{E::DescriptorPoolExhausted, 13U},
        std::pair{E::FrameAllocatorExhausted, 14U},
        std::pair{E::InvalidPath, 15U},
        std::pair{E::AlreadyExists, 16U},
        std::pair{E::ComponentTypeNotFound, 17U},
        std::pair{E::SchemaVersionMismatch, 18U},
        std::pair{E::EntityNotFound, 19U},
        std::pair{E::EntityVersionMismatch, 20U},
        std::pair{E::ComponentRequired, 21U},
        std::pair{E::ComponentTypeMismatch, 22U},
        std::pair{E::AssetNotFound, 23U},
        std::pair{E::AssetCorrupted, 24U},
        std::pair{E::AssetVersionMismatch, 25U},
        std::pair{E::ResourceNotFound, 26U},
        std::pair{E::ResourceTypeMismatch, 27U},
        std::pair{E::ResourceNotLoaded, 28U},
        std::pair{E::JobSystemNotInitialized, 29U},
        std::pair{E::JobSystemAlreadyInitialized, 30U},
        std::pair{E::JobSystemShuttingDown, 31U},
        std::pair{E::JobSubmitFailed, 32U},
        std::pair{E::JobWaitFailed, 33U},
        std::pair{E::JobExecutionFailed, 34U},
        std::pair{E::NotInitialized, 35U},
        std::pair{E::InvalidState, 36U},
        std::pair{E::PlatformFailure, 37U},
        std::pair{E::BackendFailure, 38U},
        std::pair{E::SwapchainOutOfDate, 39U},
    };
    for (const auto& [code, value] : expected) {
        EXPECT_EQ(static_cast<std::uint32_t>(code), value);
    }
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

TEST(NativeErrorDomain, NumericValuesRemainStable) {
    EXPECT_EQ(static_cast<std::uint8_t>(duct::NativeErrorDomain::Errno), 0U);
    EXPECT_EQ(static_cast<std::uint8_t>(duct::NativeErrorDomain::Win32), 1U);
    EXPECT_EQ(static_cast<std::uint8_t>(duct::NativeErrorDomain::HResult), 2U);
    EXPECT_EQ(static_cast<std::uint8_t>(duct::NativeErrorDomain::Vulkan), 3U);
}

TEST(Result, MapTransfersMoveOnlyValuesAndCallables) {
    auto result = MakeValue(false).Map([offset = std::make_unique<int>(1)](auto value) {
        *value += *offset;
        return value;
    });
    ASSERT_TRUE(result.IsOk());
    EXPECT_EQ(*result.Unwrap(), 42);
}

TEST(Result, MapCanDiscardTheSuccessValue) {
    int observed = 0;
    auto result = MakeValue(false).Map([&](auto value) { observed = *value; });
    static_assert(std::is_same_v<decltype(result), duct::Result<void>>);
    EXPECT_TRUE(result.IsOk());
    EXPECT_EQ(observed, 41);
}

TEST(ResultVoid, MapCanProduceAMoveOnlyValue) {
    auto result = duct::Result<void>::Ok().Map([] { return std::make_unique<int>(42); });
    ASSERT_TRUE(result.IsOk());
    EXPECT_EQ(*result.Unwrap(), 42);
}

TEST(ResultVoid, MapCanReturnVoid) {
    int calls = 0;
    auto result = duct::Result<void>::Ok().Map([&] { ++calls; });
    EXPECT_TRUE(result.IsOk());
    EXPECT_EQ(calls, 1);
}

TEST(Result, MapSupportsMemberInvocation) {
    auto result = duct::Result<std::string>::Ok("value").Map(&std::string::size);
    ASSERT_TRUE(result.IsOk());
    EXPECT_EQ(result.Unwrap(), 5U);
}

TEST(Result, CompositionPreservesTheEntireErrorAndSkipsCallbacks) {
    duct::Error error(duct::ErrorCode::BackendFailure, "submission failed",
                      duct::ErrorSubsystem::Rendering,
                      duct::NativeErrorCode{duct::NativeErrorDomain::Vulkan, -4});
    error = std::move(error)
                .WithContext("submitting frame")
                .WithRelated(duct::Error(duct::ErrorCode::InvalidState, "cleanup failed",
                                         duct::ErrorSubsystem::Core));
    const auto expected = duct::FormatError(error);
    int calls = 0;
    auto result = duct::Result<int>::Err(std::move(error))
                      .Map([&](int) { ++calls; })
                      .AndThen([&] {
                          ++calls;
                          return duct::Result<int>::Ok(1);
                      })
                      .AndThen([&](int) {
                          ++calls;
                          return duct::Result<void>::Ok();
                      })
                      .Map([&] {
                          ++calls;
                          return 42;
                      });
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(calls, 0);
    EXPECT_EQ(duct::FormatError(result.GetError()), expected);
}

TEST(Result, AndThenPassesMoveOnlyValueToFallibleOperation) {
    auto result =
        MakeValue(false).AndThen([](auto value) { return duct::Result<int>::Ok(*value + 1); });
    ASSERT_TRUE(result.IsOk());
    EXPECT_EQ(result.Unwrap(), 42);
}

TEST(Result, AndThenPreservesFailureFromTheNextOperation) {
    const auto expectedOrigin = std::source_location::current();
    auto result = MakeValue(false).AndThen([&](auto) {
        return duct::Result<void>::Err(duct::ErrorCode::PermissionDenied, "read only",
                                       duct::ErrorSubsystem::Core, expectedOrigin);
    });
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::PermissionDenied);
    EXPECT_EQ(result.GetError().Origin().line(), expectedOrigin.line());
}

TEST(ResultVoid, AndThenRunsAfterSuccess) {
    auto result = duct::Result<void>::Ok().AndThen([] { return MakeValue(false); });
    ASSERT_TRUE(result.IsOk());
    EXPECT_EQ(*result.Unwrap(), 41);
}

TEST(ResultVoid, AndThenCanReturnVoid) {
    auto result = duct::Result<void>::Ok().AndThen([] { return duct::Result<void>::Ok(); });
    EXPECT_TRUE(result.IsOk());
}

TEST(Result, UnwrapOrMovesSuccessAndDisposesUnusedDefault) {
    auto lifetime = std::make_shared<int>(1);
    std::weak_ptr<int> observed = lifetime;
    auto result = duct::Result<std::shared_ptr<int>>::Ok(std::make_shared<int>(42));
    auto value = std::move(result).UnwrapOr(std::move(lifetime));
    EXPECT_EQ(*value, 42);
    EXPECT_TRUE(observed.expired());
}

TEST(Result, UnwrapOrMovesDefaultOnError) {
    auto value = MakeValue(true).UnwrapOr(std::make_unique<int>(7));
    ASSERT_NE(value, nullptr);
    EXPECT_EQ(*value, 7);
}

TEST(Result, CompositionReleasesValuesAcrossRepeatedSuccessAndFailure) {
    for (int iteration = 0; iteration < 128; ++iteration) {
        auto value = std::make_shared<int>(iteration);
        std::weak_ptr<int> observed = value;
        auto result =
            duct::Result<std::shared_ptr<int>>::Ok(std::move(value))
                .AndThen([iteration](auto owned) -> duct::Result<int> {
                    if (iteration % 2 == 0) {
                        return duct::Result<int>::Err(duct::ErrorCode::InvalidData,
                                                      "rejected input", duct::ErrorSubsystem::Core);
                    }
                    return duct::Result<int>::Ok(*owned);
                });
        EXPECT_TRUE(observed.expired()) << iteration;
        EXPECT_EQ(result.IsErr(), iteration % 2 == 0);
    }
}

TEST(Result, CompositionConsumesSuccessAndErrorSources) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";
    EXPECT_DEATH(
        {
            auto source = MakeValue(false);
            auto mapped = std::move(source).Map([](auto value) { return value; });
            (void)source.IsOk();
        },
        "consumed");
    EXPECT_DEATH(
        {
            auto source = MakeValue(true);
            auto mapped = std::move(source).Map([](auto value) { return value; });
            (void)source.IsErr();
        },
        "consumed");
    EXPECT_DEATH(
        {
            auto source = MakeValue(false);
            auto chained =
                std::move(source).AndThen([](auto value) { return duct::Result<int>::Ok(*value); });
            (void)source.IsOk();
        },
        "consumed");
}

TEST(ResultVoid, CompositionConsumesTheSource) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";
    EXPECT_DEATH(
        {
            auto source = duct::Result<void>::Ok();
            auto mapped = std::move(source).Map([] { return 42; });
            (void)source.IsOk();
        },
        "consumed");
    EXPECT_DEATH(
        {
            auto source = duct::Result<void>::Ok();
            auto chained = std::move(source).AndThen([] { return duct::Result<void>::Ok(); });
            (void)source.IsOk();
        },
        "consumed");
}

TEST(Result, UnwrapOrConsumesEitherState) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";
    for (bool fail : {false, true}) {
        EXPECT_DEATH(
            {
                auto source = MakeValue(fail);
                auto value = std::move(source).UnwrapOr(std::make_unique<int>(1));
                (void)source.IsOk();
            },
            "consumed");
    }
}

TEST(Result, CompositionRejectsAlreadyConsumedInputs) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";
    EXPECT_DEATH({ (void)MakeConsumedValueResult().Map([](int n) { return n; }); }, "consumed");
    EXPECT_DEATH(
        {
            (void)MakeConsumedValueResult().AndThen([](int n) { return duct::Result<int>::Ok(n); });
        },
        "consumed");
    EXPECT_DEATH({ (void)MakeConsumedValueResult().UnwrapOr(0); }, "consumed");
    EXPECT_DEATH({ (void)MakeConsumedVoidResult().Map([] { return 1; }); }, "consumed");
    EXPECT_DEATH(
        { (void)MakeConsumedVoidResult().AndThen([] { return duct::Result<void>::Ok(); }); },
        "consumed");
}

TEST(Result, TryContextIsLazyAndEvaluatesTheOperationOnce) {
    for (bool fail : {false, true}) {
        int operations = 0;
        int contexts = 0;
        std::uint_least32_t expectedLine = 0;
        const auto run = [&]() -> duct::Result<int> {
            auto operation = [&]() -> duct::Result<void> {
                ++operations;
                if (fail) {
                    return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "invalid",
                                                   duct::ErrorSubsystem::Core);
                }
                return duct::Result<void>::Ok();
            };
            expectedLine = __LINE__ + 1;
            DUCT_TRY(operation(), (++contexts, std::string("loading config")));
            return duct::Result<int>::Ok(42);
        };
        auto result = run();
        EXPECT_EQ(operations, 1);
        EXPECT_EQ(contexts, fail ? 1 : 0);
        ASSERT_EQ(result.IsErr(), fail);
        if (fail) {
            ASSERT_EQ(result.GetError().Contexts().size(), 1U);
            EXPECT_EQ(result.GetError().Contexts()[0].message, "loading config");
            EXPECT_EQ(result.GetError().Contexts()[0].location.line(), expectedLine);
        } else {
            EXPECT_EQ(result.Unwrap(), 42);
        }
    }
}

TEST(Result, TryAssignContextPreservesErrorAndTransfersMoveOnlyValue) {
    for (bool fail : {false, true}) {
        int contexts = 0;
        std::uint_least32_t expectedLine = 0;
        const auto run = [&]() -> duct::Result<int> {
            expectedLine = __LINE__ + 1;
            DUCT_TRY_ASSIGN(auto value, MakeValue(fail), (++contexts, "loading asset"));
            return duct::Result<int>::Ok(*value);
        };
        auto result = run();
        EXPECT_EQ(contexts, fail ? 1 : 0);
        ASSERT_EQ(result.IsErr(), fail);
        if (fail) {
            EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
            EXPECT_EQ(result.GetError().Message(), "value failed");
            ASSERT_EQ(result.GetError().Contexts().size(), 1U);
            EXPECT_EQ(result.GetError().Contexts()[0].message, "loading asset");
            EXPECT_EQ(result.GetError().Contexts()[0].location.line(), expectedLine);
        } else {
            EXPECT_EQ(result.Unwrap(), 41);
        }
    }
}
