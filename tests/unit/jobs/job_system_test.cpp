#include "engine/jobs/jobs.h"

#include <gtest/gtest.h>

#include <atomic>
#include <thread>

using duct::ErrorCode;
using duct::jobs::JobContext;
using duct::jobs::JobDesc;
using duct::jobs::JobSystem;
using duct::jobs::JobSystemDesc;

TEST(JobSystem, InitializeAndShutdownTransitionsState) {
    JobSystem system;
    EXPECT_FALSE(system.IsInitialized());
    EXPECT_TRUE(system.WorkerCount() == 0);

    auto initResult = system.Initialize(JobSystemDesc{});
    ASSERT_TRUE(initResult.IsOk());
    EXPECT_TRUE(system.IsInitialized());
    EXPECT_TRUE(system.WorkerCount() >= 1);

    auto shutdownResult = system.Shutdown();
    ASSERT_TRUE(shutdownResult.IsOk());
    EXPECT_FALSE(system.IsInitialized());
    EXPECT_TRUE(system.WorkerCount() == 0);
}

TEST(JobSystem, DoubleInitializeReturnsAlreadyInitialized) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{}).IsOk());

    auto secondInit = system.Initialize(JobSystemDesc{});
    ASSERT_TRUE(secondInit.IsErr());
    EXPECT_TRUE(secondInit.GetError() == ErrorCode::JobSystemAlreadyInitialized);

    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystem, SubmitBeforeInitializeReturnsNotInitialized) {
    JobSystem system;

    auto result = system.Submit(JobDesc{.body = [](JobContext&) {}});
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == ErrorCode::JobSystemNotInitialized);
}

TEST(JobSystem, MainThreadOnlyRunsOnOwningThreadAndProvidesScratchAllocator) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

    const auto ownerThreadId = std::this_thread::get_id();
    std::thread::id executionThreadId;
    std::atomic<std::uint32_t> workerIndex = 99;
    std::atomic<bool> sawAllocator = false;

    auto submitResult = system.Submit(JobDesc{
        .body =
            [&](JobContext& context) {
                executionThreadId = std::this_thread::get_id();
                workerIndex.store(context.workerIndex, std::memory_order_release);
                sawAllocator.store(context.scratchAllocator != nullptr, std::memory_order_release);
            },
        .debugName = "main-thread-only",
        .mainThreadOnly = true,
    });
    ASSERT_TRUE(submitResult.IsOk());

    auto counter = std::move(submitResult).Unwrap();
    ASSERT_TRUE(system.Wait(counter).IsOk());
    EXPECT_TRUE(system.IsComplete(counter));
    EXPECT_TRUE(executionThreadId == ownerThreadId);
    EXPECT_TRUE(workerIndex.load(std::memory_order_acquire) == 0);
    EXPECT_TRUE(sawAllocator.load(std::memory_order_acquire));

    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystem, SingleThreadModeCompletesInline) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.singleThread = true}).IsOk());
    EXPECT_TRUE(system.WorkerCount() == 1);

    const auto ownerThreadId = std::this_thread::get_id();
    std::thread::id executionThreadId;
    std::atomic<bool> ran = false;

    auto submitResult = system.Submit(JobDesc{
        .body =
            [&](JobContext& context) {
                executionThreadId = std::this_thread::get_id();
                ran.store(context.scratchAllocator != nullptr, std::memory_order_release);
            },
        .debugName = "single-thread-inline",
    });
    ASSERT_TRUE(submitResult.IsOk());

    auto counter = std::move(submitResult).Unwrap();
    EXPECT_TRUE(ran.load(std::memory_order_acquire));
    EXPECT_TRUE(executionThreadId == ownerThreadId);
    EXPECT_TRUE(system.IsComplete(counter));
    EXPECT_TRUE(system.Wait(counter).IsOk());

    EXPECT_TRUE(system.Shutdown().IsOk());
}
