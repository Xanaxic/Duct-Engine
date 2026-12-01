#include "engine/jobs/jobs.h"

#include "engine/core/memory/scratch_allocator.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>

using duct::ErrorCode;
using duct::jobs::JobContext;
using duct::jobs::JobCounter;
using duct::jobs::JobDesc;
using duct::jobs::JobSystem;
using duct::jobs::JobSystemDesc;

namespace {

auto WaitUntilComplete(JobSystem& system, const JobCounter& counter) -> bool {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!system.IsComplete(counter)) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

} // namespace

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
    EXPECT_TRUE(secondInit.GetError().Code() == ErrorCode::JobSystemAlreadyInitialized);

    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystem, SubmitBeforeInitializeReturnsNotInitialized) {
    JobSystem system;

    auto result = system.Submit(JobDesc{.body = [](JobContext&) {}});
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == ErrorCode::JobSystemNotInitialized);
}

TEST(JobSystem, WorkerOnlyJobsNeverRunOnTheOwner) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());
    const auto owner = std::this_thread::get_id();
    std::thread::id worker;
    std::uint32_t index = 0;
    const auto submitted = system.SubmitWorker({.body = [&](JobContext& context) {
        worker = std::this_thread::get_id();
        index = context.workerIndex;
    }});
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    ASSERT_TRUE(WaitUntilComplete(system, submitted.Unwrap()));
    ASSERT_TRUE(system.Wait(submitted.Unwrap()).IsOk());
    EXPECT_NE(worker, owner);
    EXPECT_NE(index, 0U);
    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystem, WorkerOnlyJobsRejectSingleThreadModeWithoutExecuting) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.singleThread = true}).IsOk());
    bool executed = false;
    const auto submitted = system.SubmitWorker({.body = [&](JobContext&) { executed = true; }});
    ASSERT_TRUE(submitted.IsErr());
    EXPECT_EQ(submitted.GetError().Code(), ErrorCode::JobSubmitFailed);
    EXPECT_FALSE(executed);
    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystem, DestructorFromNonOwnerTerminatesWhenSchedulerIsInitialized) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    EXPECT_DEATH(
        {
            auto system = std::make_unique<JobSystem>();
            ASSERT_TRUE(system->Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

            std::thread destroyThread([system = std::move(system)]() mutable { system.reset(); });
            destroyThread.join();
        },
        "owning thread");
}

TEST(JobSystem, DestructorTerminatesWhenImplicitShutdownReportsFailure) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    EXPECT_DEATH(
        {
            JobSystem system;
            ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

            auto submitResult = system.Submit(JobDesc{
                .body = [](JobContext&) { throw std::runtime_error("implicit shutdown failure"); },
                .debugName = "implicit-shutdown-failing-job",
                .mainThreadOnly = true,
            });
            ASSERT_TRUE(submitResult.IsOk());
        },
        "implicit Shutdown\\(\\) failed");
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
                sawAllocator.store(dynamic_cast<duct::memory::ScratchAllocator*>(
                                       context.scratchAllocator) != nullptr,
                                   std::memory_order_release);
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

TEST(JobSystem, RegularJobReceivesScratchAllocator) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

    std::atomic<bool> sawScratch = false;
    std::atomic<bool> allocated = false;
    auto submitResult = system.Submit(JobDesc{
        .body =
            [&](JobContext& context) {
                sawScratch.store(dynamic_cast<duct::memory::ScratchAllocator*>(
                                     context.scratchAllocator) != nullptr,
                                 std::memory_order_release);
                if (context.scratchAllocator != nullptr) {
                    void* allocation =
                        context.scratchAllocator->Allocate(duct::memory::AllocationDesc{
                            64U,
                            16U,
                            duct::memory::AllocationDomain::Frame,
                            "regular-job-scratch",
                        });
                    allocated.store(allocation != nullptr, std::memory_order_release);
                }
            },
        .debugName = "regular-job-scratch",
    });
    ASSERT_TRUE(submitResult.IsOk());

    auto counter = std::move(submitResult).Unwrap();
    ASSERT_TRUE(system.Wait(counter).IsOk());
    EXPECT_TRUE(sawScratch.load(std::memory_order_acquire));
    EXPECT_TRUE(allocated.load(std::memory_order_acquire));

    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystem, MainThreadOnlyWaitFromNonOwnerDoesNotRunPinnedWork) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

    const auto ownerThreadId = std::this_thread::get_id();
    std::thread::id executionThreadId;
    std::atomic<bool> ran = false;

    auto submitResult = system.Submit(JobDesc{
        .body =
            [&](JobContext&) {
                executionThreadId = std::this_thread::get_id();
                ran.store(true, std::memory_order_release);
            },
        .debugName = "main-thread-only-non-owner-wait",
        .mainThreadOnly = true,
    });
    ASSERT_TRUE(submitResult.IsOk());
    auto counter = std::move(submitResult).Unwrap();

    std::atomic<bool> waitReturned = false;
    std::atomic<ErrorCode> waitError = ErrorCode::Unknown;
    std::thread waiter([&] {
        auto waitResult = system.Wait(counter);
        if (waitResult.IsErr()) {
            waitError.store(waitResult.GetError().Code(), std::memory_order_release);
        }
        waitReturned.store(true, std::memory_order_release);
    });
    waiter.join();

    EXPECT_TRUE(waitReturned.load(std::memory_order_acquire));
    EXPECT_TRUE(waitError.load(std::memory_order_acquire) == ErrorCode::JobWaitFailed);
    EXPECT_FALSE(ran.load(std::memory_order_acquire));

    ASSERT_TRUE(system.PumpMainThreadJobs().IsOk());
    ASSERT_TRUE(system.Wait(counter).IsOk());
    EXPECT_TRUE(ran.load(std::memory_order_acquire));
    EXPECT_TRUE(executionThreadId == ownerThreadId);

    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystem, PumpMainThreadJobsFromNonOwnerReturnsJobWaitFailed) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

    std::atomic<ErrorCode> pumpError = ErrorCode::Unknown;
    std::thread pumpThread([&] {
        auto pumpResult = system.PumpMainThreadJobs();
        if (pumpResult.IsErr()) {
            pumpError.store(pumpResult.GetError().Code(), std::memory_order_release);
        }
    });
    pumpThread.join();

    EXPECT_TRUE(pumpError.load(std::memory_order_acquire) == ErrorCode::JobWaitFailed);
    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystem, MainThreadOnlySubmittedFromWorkerRunsWhenOwnerPumps) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

    const auto ownerThreadId = std::this_thread::get_id();
    std::thread::id executionThreadId;
    std::atomic<bool> ran = false;
    std::atomic<bool> submitOk = false;
    std::atomic<ErrorCode> submitError = ErrorCode::Unknown;
    JobCounter counter;

    std::thread submitThread([&] {
        auto submitResult = system.Submit(JobDesc{
            .body =
                [&](JobContext&) {
                    executionThreadId = std::this_thread::get_id();
                    ran.store(true, std::memory_order_release);
                },
            .debugName = "worker-submitted-main-thread-only",
            .mainThreadOnly = true,
        });
        if (submitResult.IsOk()) {
            counter = std::move(submitResult).Unwrap();
            submitOk.store(true, std::memory_order_release);
        } else {
            submitError.store(submitResult.GetError().Code(), std::memory_order_release);
        }
    });
    submitThread.join();

    ASSERT_TRUE(submitOk.load(std::memory_order_acquire));
    EXPECT_TRUE(submitError.load(std::memory_order_acquire) == ErrorCode::Unknown);
    EXPECT_FALSE(ran.load(std::memory_order_acquire));

    ASSERT_TRUE(system.PumpMainThreadJobs().IsOk());
    ASSERT_TRUE(system.Wait(counter).IsOk());
    EXPECT_TRUE(ran.load(std::memory_order_acquire));
    EXPECT_TRUE(executionThreadId == ownerThreadId);

    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystem, OwnerWaitForRegularJobDoesNotPumpUnrelatedPinnedWork) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

    std::mutex mutex;
    std::condition_variable cv;
    bool regularStarted = false;
    bool allowRegularExit = false;
    std::atomic<bool> pinnedRan = false;
    std::atomic<bool> pinnedRanBeforeRegularRelease = false;

    auto pinnedSubmit = system.Submit(JobDesc{
        .body = [&](JobContext&) { pinnedRan.store(true, std::memory_order_release); },
        .debugName = "unrelated-pinned-job",
        .mainThreadOnly = true,
    });
    ASSERT_TRUE(pinnedSubmit.IsOk());
    auto pinnedCounter = std::move(pinnedSubmit).Unwrap();

    auto regularSubmit = system.Submit(JobDesc{
        .body =
            [&](JobContext&) {
                {
                    std::lock_guard lock(mutex);
                    regularStarted = true;
                }
                cv.notify_all();

                std::unique_lock lock(mutex);
                cv.wait(lock, [&] { return allowRegularExit; });
            },
        .debugName = "regular-blocking-job",
    });
    ASSERT_TRUE(regularSubmit.IsOk());
    auto regularCounter = std::move(regularSubmit).Unwrap();

    {
        std::unique_lock lock(mutex);
        cv.wait(lock, [&] { return regularStarted; });
    }

    std::thread releaseThread([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        pinnedRanBeforeRegularRelease.store(pinnedRan.load(std::memory_order_acquire),
                                            std::memory_order_release);
        {
            std::lock_guard lock(mutex);
            allowRegularExit = true;
        }
        cv.notify_all();
    });

    auto waitResult = system.Wait(regularCounter);
    releaseThread.join();

    ASSERT_TRUE(waitResult.IsOk());
    EXPECT_FALSE(pinnedRanBeforeRegularRelease.load(std::memory_order_acquire));
    EXPECT_FALSE(pinnedRan.load(std::memory_order_acquire));

    ASSERT_TRUE(system.PumpMainThreadJobs().IsOk());
    ASSERT_TRUE(system.Wait(pinnedCounter).IsOk());
    EXPECT_TRUE(pinnedRan.load(std::memory_order_acquire));

    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystem, PinnedBodyExceptionIsReportedByPumpAndWait) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

    auto submitResult = system.Submit(JobDesc{
        .body = [](JobContext&) { throw std::runtime_error("pinned job failed"); },
        .debugName = "throwing-pinned-job",
        .mainThreadOnly = true,
    });
    ASSERT_TRUE(submitResult.IsOk());
    auto counter = std::move(submitResult).Unwrap();

    auto pumpResult = system.PumpMainThreadJobs();
    ASSERT_TRUE(pumpResult.IsErr());
    EXPECT_TRUE(pumpResult.GetError().Code() == ErrorCode::JobExecutionFailed);

    auto waitResult = system.Wait(counter);
    ASSERT_TRUE(waitResult.IsErr());
    EXPECT_TRUE(waitResult.GetError().Code() == ErrorCode::JobExecutionFailed);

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
                ran.store(dynamic_cast<duct::memory::ScratchAllocator*>(context.scratchAllocator) !=
                              nullptr,
                          std::memory_order_release);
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

TEST(JobSystem, SingleThreadScratchIsResetBetweenJobs) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.singleThread = true}).IsOk());

    auto firstSubmit = system.Submit(JobDesc{
        .body =
            [](JobContext& context) {
                ASSERT_TRUE(context.scratchAllocator != nullptr);
                void* allocation = context.scratchAllocator->Allocate(duct::memory::AllocationDesc{
                    128U,
                    16U,
                    duct::memory::AllocationDomain::Frame,
                    "single-thread-scratch-reset",
                });
                ASSERT_TRUE(allocation != nullptr);
            },
        .debugName = "scratch-reset-first",
    });
    ASSERT_TRUE(firstSubmit.IsOk());

    auto secondSubmit = system.Submit(JobDesc{
        .body =
            [](JobContext& context) {
                ASSERT_TRUE(context.scratchAllocator != nullptr);
                auto reportResult = context.scratchAllocator->ReportLeaks();
                ASSERT_TRUE(reportResult.IsOk());
                const duct::memory::AllocationReport report = reportResult.Unwrap();
                EXPECT_TRUE(report.totalLiveAllocationCount == 0U);
                EXPECT_TRUE(report.totalCurrentBytes == 0U);
            },
        .debugName = "scratch-reset-second",
    });
    ASSERT_TRUE(secondSubmit.IsOk());

    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystem, SingleThreadScratchIsRestoredAfterException) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.singleThread = true}).IsOk());

    auto failingSubmit = system.Submit(JobDesc{
        .body =
            [](JobContext& context) {
                ASSERT_TRUE(context.scratchAllocator != nullptr);
                ASSERT_TRUE(context.scratchAllocator->Allocate(duct::memory::AllocationDesc{
                                96U,
                                16U,
                                duct::memory::AllocationDomain::Frame,
                                "throwing-scratch-job",
                            }) != nullptr);
                throw std::runtime_error("scratch job failed");
            },
        .debugName = "scratch-throwing-job",
    });
    ASSERT_TRUE(failingSubmit.IsErr());
    EXPECT_TRUE(failingSubmit.GetError().Code() == ErrorCode::JobExecutionFailed);

    auto followupSubmit = system.Submit(JobDesc{
        .body =
            [](JobContext& context) {
                ASSERT_TRUE(context.scratchAllocator != nullptr);
                auto reportResult = context.scratchAllocator->ReportLeaks();
                ASSERT_TRUE(reportResult.IsOk());
                const duct::memory::AllocationReport report = reportResult.Unwrap();
                EXPECT_TRUE(report.totalLiveAllocationCount == 0U);
                EXPECT_TRUE(report.totalCurrentBytes == 0U);
            },
        .debugName = "scratch-after-throw",
    });
    ASSERT_TRUE(followupSubmit.IsOk());

    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystem, SingleThreadMainThreadOnlySubmitFromNonOwnerIsRejected) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.singleThread = true}).IsOk());

    std::atomic<ErrorCode> submitError = ErrorCode::Unknown;
    std::thread submitThread([&] {
        auto submitResult = system.Submit(JobDesc{
            .body = [](JobContext&) {},
            .debugName = "single-thread-main-thread-only-from-non-owner",
            .mainThreadOnly = true,
        });
        if (submitResult.IsErr()) {
            submitError.store(submitResult.GetError().Code(), std::memory_order_release);
        }
    });
    submitThread.join();

    EXPECT_TRUE(submitError.load(std::memory_order_acquire) == ErrorCode::JobSubmitFailed);
    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystem, SingleThreadRegularSubmitFromNonOwnerIsRejected) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.singleThread = true}).IsOk());

    std::atomic<ErrorCode> submitError = ErrorCode::Unknown;
    std::thread submitThread([&] {
        auto submitResult = system.Submit(JobDesc{
            .body = [](JobContext&) {},
            .debugName = "single-thread-regular-from-non-owner",
        });
        if (submitResult.IsErr()) {
            submitError.store(submitResult.GetError().Code(), std::memory_order_release);
        }
    });
    submitThread.join();

    EXPECT_TRUE(submitError.load(std::memory_order_acquire) == ErrorCode::JobSubmitFailed);
    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystem, SingleThreadBodyExceptionReturnsExecutionFailureAndKeepsShutdownClean) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.singleThread = true}).IsOk());

    auto submitResult = system.Submit(JobDesc{
        .body = [](JobContext&) { throw std::runtime_error("inline job failed"); },
        .debugName = "single-thread-throwing-job",
    });

    ASSERT_TRUE(submitResult.IsErr());
    EXPECT_TRUE(submitResult.GetError().Code() == ErrorCode::JobExecutionFailed);
    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystem, WorkerBodyExceptionIsReportedByWait) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

    auto submitResult = system.Submit(JobDesc{
        .body = [](JobContext&) { throw std::runtime_error("worker job failed"); },
        .debugName = "throwing-worker-job",
    });
    ASSERT_TRUE(submitResult.IsOk());

    auto counter = std::move(submitResult).Unwrap();
    ASSERT_TRUE(WaitUntilComplete(system, counter));
    EXPECT_TRUE(system.IsComplete(counter));

    auto waitResult = system.Wait(counter);
    ASSERT_TRUE(waitResult.IsErr());
    EXPECT_EQ(waitResult.GetError().Code(), ErrorCode::JobExecutionFailed);
    EXPECT_NE(std::string(waitResult.GetError().Message()).find("worker job failed"),
              std::string::npos);
    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystem, FailedCounterStaysObservableUntilWaitedAndRecyclesWithNewGeneration) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

    auto failureSubmit = system.Submit(JobDesc{
        .body = [](JobContext&) { throw std::runtime_error("failed-counter-unconsumed"); },
        .debugName = "failed-counter-unconsumed",
    });
    ASSERT_TRUE(failureSubmit.IsOk());
    auto failureCounter = std::move(failureSubmit).Unwrap();
    ASSERT_TRUE(WaitUntilComplete(system, failureCounter));
    EXPECT_TRUE(system.IsComplete(failureCounter));

    std::atomic<int> extras = 0;
    for (int i = 0; i < 8; ++i) {
        auto extraSubmit = system.Submit(JobDesc{
            .body = [&](JobContext&) { extras.fetch_add(1, std::memory_order_relaxed); },
            .debugName = "failed-counter-recycle-probe",
        });
        ASSERT_TRUE(extraSubmit.IsOk()) << "extra " << i;
        ASSERT_TRUE(system.Wait(std::move(extraSubmit).Unwrap()).IsOk()) << "extra " << i;
    }

    auto waitResult = system.Wait(failureCounter);
    ASSERT_TRUE(waitResult.IsErr());
    EXPECT_EQ(waitResult.GetError().Code(), ErrorCode::JobExecutionFailed);
    EXPECT_NE(std::string(waitResult.GetError().Message()).find("failed-counter-unconsumed"),
              std::string::npos);

    std::mutex mutex;
    std::condition_variable cv;
    bool started = false;
    bool release = false;
    auto liveSubmit = system.Submit(JobDesc{
        .body =
            [&](JobContext&) {
                {
                    std::lock_guard lock(mutex);
                    started = true;
                }
                cv.notify_all();
                std::unique_lock lock(mutex);
                cv.wait(lock, [&] { return release; });
            },
        .debugName = "failed-counter-live-generation",
    });
    ASSERT_TRUE(liveSubmit.IsOk());
    auto liveCounter = std::move(liveSubmit).Unwrap();
    {
        std::unique_lock lock(mutex);
        cv.wait(lock, [&] { return started; });
    }

    EXPECT_TRUE(system.IsComplete(failureCounter));
    EXPECT_TRUE(system.Wait(failureCounter).IsOk());
    EXPECT_FALSE(system.IsComplete(liveCounter));

    {
        std::lock_guard lock(mutex);
        release = true;
    }
    cv.notify_all();
    EXPECT_TRUE(system.Wait(liveCounter).IsOk());
    EXPECT_EQ(extras.load(std::memory_order_relaxed), 8);
    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystem, SlotCountsTrackSubmitCompletionAndShutdown) {
    JobSystem system;
    EXPECT_EQ(system.SlotCount(), 0U);
    EXPECT_EQ(system.FreeSlotCount(), 0U);
    EXPECT_EQ(system.FailedSlotCount(), 0U);

    ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

    std::mutex mutex;
    std::condition_variable cv;
    bool started = false;
    bool release = false;
    auto submitResult = system.Submit(JobDesc{
        .body =
            [&](JobContext&) {
                {
                    std::lock_guard lock(mutex);
                    started = true;
                }
                cv.notify_all();
                std::unique_lock lock(mutex);
                cv.wait(lock, [&] { return release; });
            },
        .debugName = "slot-count-live-job",
    });
    ASSERT_TRUE(submitResult.IsOk());
    auto counter = std::move(submitResult).Unwrap();

    {
        std::unique_lock lock(mutex);
        cv.wait(lock, [&] { return started; });
    }
    EXPECT_EQ(system.SlotCount(), 1U);
    EXPECT_EQ(system.FreeSlotCount(), 0U);
    EXPECT_EQ(system.FailedSlotCount(), 0U);

    {
        std::lock_guard lock(mutex);
        release = true;
    }
    cv.notify_all();
    ASSERT_TRUE(system.Wait(counter).IsOk());
    EXPECT_EQ(system.SlotCount(), 1U);
    EXPECT_EQ(system.FreeSlotCount(), 1U);
    EXPECT_EQ(system.FailedSlotCount(), 0U);

    ASSERT_TRUE(system.Shutdown().IsOk());
    EXPECT_EQ(system.SlotCount(), 0U);
    EXPECT_EQ(system.FreeSlotCount(), 0U);
    EXPECT_EQ(system.FailedSlotCount(), 0U);
}

TEST(JobSystem, FailedSlotCountTracksFailureUntilWaitConsumesIt) {
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.workerCount = 2}).IsOk());

    auto submitResult = system.Submit(JobDesc{
        .body = [](JobContext&) { throw std::runtime_error("failed-slot-count"); },
        .debugName = "failed-slot-count",
    });
    ASSERT_TRUE(submitResult.IsOk());
    auto counter = std::move(submitResult).Unwrap();
    ASSERT_TRUE(WaitUntilComplete(system, counter));
    EXPECT_EQ(system.FailedSlotCount(), 1U);

    auto waitResult = system.Wait(counter);
    ASSERT_TRUE(waitResult.IsErr());
    EXPECT_EQ(waitResult.GetError().Code(), ErrorCode::JobExecutionFailed);
    EXPECT_EQ(system.FailedSlotCount(), 0U);

    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystem, RepeatedSuccessAndFailureCyclesKeepScratchAllocatorAtBaseline) {
    // Single-thread inline path only: scratch mark restore across success/failure, not
    // multi-worker lifetime or concurrent pressure.
    JobSystem system;
    ASSERT_TRUE(system.Initialize(JobSystemDesc{.singleThread = true}).IsOk());

    constexpr int kCycles = 16;
    std::size_t firstCycleHighWater = 0;
    for (int cycle = 0; cycle < kCycles; ++cycle) {
        auto successSubmit = system.Submit(JobDesc{
            .body =
                [](JobContext& context) {
                    ASSERT_NE(context.scratchAllocator, nullptr);
                    ASSERT_NE(context.scratchAllocator->Allocate(duct::memory::AllocationDesc{
                                  256U, 16U, duct::memory::AllocationDomain::Frame,
                                  "scratch-cycle-success"}),
                              nullptr);
                },
            .debugName = "scratch-cycle-success",
        });
        ASSERT_TRUE(successSubmit.IsOk()) << "cycle " << cycle;

        auto failureSubmit = system.Submit(JobDesc{
            .body =
                [](JobContext& context) {
                    ASSERT_NE(context.scratchAllocator, nullptr);
                    ASSERT_NE(context.scratchAllocator->Allocate(duct::memory::AllocationDesc{
                                  256U, 16U, duct::memory::AllocationDomain::Frame,
                                  "scratch-cycle-failure"}),
                              nullptr);
                    throw std::runtime_error("scratch cycle failure");
                },
            .debugName = "scratch-cycle-failure",
        });
        ASSERT_TRUE(failureSubmit.IsErr()) << "cycle " << cycle;
        EXPECT_EQ(failureSubmit.GetError().Code(), ErrorCode::JobExecutionFailed)
            << "cycle " << cycle;

        auto probeSubmit = system.Submit(JobDesc{
            .body =
                [&](JobContext& context) {
                    ASSERT_NE(context.scratchAllocator, nullptr);
                    auto reportResult = context.scratchAllocator->ReportLeaks();
                    ASSERT_TRUE(reportResult.IsOk());
                    const duct::memory::AllocationReport report = reportResult.Unwrap();
                    EXPECT_EQ(report.totalLiveAllocationCount, 0U) << "cycle " << cycle;
                    EXPECT_EQ(report.totalCurrentBytes, 0U) << "cycle " << cycle;

                    const auto highWater =
                        static_cast<duct::memory::ScratchAllocator*>(context.scratchAllocator)
                            ->GetHighWaterBytes();
                    if (cycle == 0) {
                        firstCycleHighWater = highWater;
                    } else {
                        EXPECT_EQ(highWater, firstCycleHighWater) << "cycle " << cycle;
                    }
                },
            .debugName = "scratch-cycle-probe",
        });
        ASSERT_TRUE(probeSubmit.IsOk()) << "cycle " << cycle;
    }

    EXPECT_GT(firstCycleHighWater, 0U);
    EXPECT_TRUE(system.Shutdown().IsOk());
}
